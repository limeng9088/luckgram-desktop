/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/tests/luckgram_test.h"
#include "luckgram/ai/ai_advisor_logic.h"

namespace {

using namespace Luckgram::AI::Advisor;

[[nodiscard]] QString U(const char *text) {
	return QString::fromUtf8(text);
}

[[nodiscard]] Line In(qint64 id, const char *name, const char *text) {
	return { id, false, U(name), QString(), U(text) };
}

[[nodiscard]] Line Out(const char *text) {
	return { 1, true, U("ignored"), QString(), U(text) };
}

} // namespace

LUCKGRAM_TEST(AiAdvisorTranscriptLocksSpeakersBySenderId) {
	const auto chat = Transcript({
		In(5, "Sam", "hi"),
		Out("hello"),
		In(6, "Sam", "me too"),
		In(5, "Sam", "again"),
		In(7, "Me", "not you"),
		In(8, "", "no name"),
	}, U("Me"), 60000);
	LG_EQUAL(chat.transcript, U(
		"Sam: hi\n"
		"Me: hello\n"
		"Sam (2): me too\n"
		"Sam: again\n"
		"Me (2): not you\n"
		"Someone: no name"));
	LG_EQUAL(chat.others, 4);
}

LUCKGRAM_TEST(AiAdvisorTranscriptTimeAndLongLines) {
	auto line = In(5, "Bob", "a\nb");
	line.time = U("12-09 01:12");
	const auto withTime = Transcript({ line }, U("Me"), 60000);
	LG_EQUAL(withTime.transcript, U("[12-09 01:12] Bob: a b"));
	LG_EQUAL(withTime.others, 1);

	auto longLine = Out("");
	longLine.text = QString(kMaxMessageChars + 50, QChar('z'));
	const auto cut = Transcript({ longLine }, U("Me"), 60000);
	LG_EQUAL(int(cut.transcript.size()), 4 + kMaxMessageChars + 1);
	LG_CHECK(cut.transcript.endsWith(U("…")));
	LG_EQUAL(cut.others, 0);
}

LUCKGRAM_TEST(AiAdvisorTranscriptKeepsTheNewestMessages) {
	auto lines = std::vector<Line>();
	for (auto i = 0; i != kContextMessages + 10; ++i) {
		auto line = In(5, "Bob", "");
		line.text = QStringLiteral("m") + QString::number(i);
		lines.push_back(line);
	}
	const auto all = Transcript(lines, U("Me"), 60000);
	const auto rows = all.transcript.split(QChar('\n'));
	LG_EQUAL(int(rows.size()), kContextMessages);
	LG_EQUAL(rows.front(), U("Bob: m10"));
	LG_EQUAL(rows.back(), U("Bob: m49"));

	const auto tight = Transcript(lines, U("Me"), 70);
	const auto few = tight.transcript.split(QChar('\n'));
	LG_CHECK(int(few.size()) < kContextMessages);
	LG_EQUAL(few.back(), U("Bob: m49"));

	const auto one = Transcript(lines, U("Me"), 1);
	LG_EQUAL(one.transcript, U("Bob: m49"));
	LG_CHECK(Transcript({}, U("Me"), 60000).transcript.isEmpty());
}

LUCKGRAM_TEST(AiAdvisorRequestWithAndWithoutNote) {
	const auto lines = std::vector<Line>{ In(5, "Alice", "周六有空吗"), Out("有") };
	const auto withNote = Request(lines, U("  我想约她看展 "), U("我"), 60000);
	LG_CHECK(withNote.startsWith(U("You are my relationship advisor")));
	LG_CHECK(withNote.contains(U("\"我\" is me")));
	LG_CHECK(withNote.contains(U("Alice: 周六有空吗\n我: 有")));
	LG_CHECK(withNote.contains(U("READ:")));
	LG_CHECK(withNote.contains(U("ALERT")));
	LG_CHECK(!withNote.contains(U("group chat")));
	LG_CHECK(withNote.endsWith(U("My note: 我想约她看展")));

	const auto noNote = Request({}, U(" \n "), U("Me"), 60000);
	LG_CHECK(noNote.contains(U("Chat (oldest first):\n(none)")));
	LG_CHECK(noNote.endsWith(U("what I could send.")));

	const auto group = Request(
		{ In(5, "A", "x"), In(6, "B", "y") },
		QString(),
		U("Me"),
		60000);
	LG_CHECK(group.contains(U("This is a group chat")));
}

LUCKGRAM_TEST(AiAdvisorRequestStaysWithinTheInputLimit) {
	auto lines = std::vector<Line>();
	for (auto i = 0; i != kContextMessages; ++i) {
		auto line = In(5, "Bob", "");
		line.text = QString(kMaxMessageChars, QChar('z'));
		lines.push_back(line);
	}
	const auto note = QString(kMaxNoteChars * 3, QChar('n'));
	const auto request = Request(lines, note, U("Me"), 8000);
	LG_CHECK(int(request.size()) <= 8000);
	LG_CHECK(request.contains(U("Bob: zzz")));
}

LUCKGRAM_TEST(AiAdvisorParseFullAnswer) {
	const auto advice = Parse(U(
		"READ: 你有点悬着。\n他三周没有主动约。\n"
		"REPLY: 1. \"周六一起吃饭吗\"\n"
		"REPLY: “等你忙完再约”\n"
		"REPLY: 最近还好吗\n"
		"REPLY: 第四条不要\n"
		"NEXT: 看他会不会给具体时间。\n"));
	auto expected = Advice();
	expected.read = U("你有点悬着。\n他三周没有主动约。");
	expected.replies = { U("周六一起吃饭吗"), U("等你忙完再约"), U("最近还好吗") };
	expected.next = U("看他会不会给具体时间。");
	LG_EQUAL(Describe(advice), Describe(expected));
	LG_CHECK(advice == expected);
}

LUCKGRAM_TEST(AiAdvisorParseMarkupCaseAndFullWidthColon) {
	const auto advice = Parse(U(
		"**Alert:** 先别转账。\n"
		"## read： 这像投资骗局。\n"
		"- Reply: 我不参与投资了\n"
		"next:保存聊天记录并报警。"));
	LG_EQUAL(advice.alert, U("先别转账。"));
	LG_EQUAL(advice.read, U("这像投资骗局。"));
	LG_EQUAL(advice.replies, QStringList({ U("我不参与投资了") }));
	LG_EQUAL(advice.next, U("保存聊天记录并报警。"));
}

LUCKGRAM_TEST(AiAdvisorParsePartialStream) {
	LG_CHECK(Parse(QString()) == Advice());
	LG_CHECK(Parse(U("RE")) == Advice());
	LG_EQUAL(Parse(U("READ: 先")).read, U("先"));

	const auto beforeTag = Parse(U("READ: 一句话。\nREP"));
	LG_EQUAL(beforeTag.read, U("一句话。"));
	LG_CHECK(beforeTag.replies.isEmpty());

	const auto emptyReply = Parse(U("READ: 一句话。\nREPLY:"));
	LG_CHECK(emptyReply.replies.isEmpty());

	const auto writing = Parse(U("READ: 一句话。\nREPLY: 好的\nREPLY: 那周"));
	LG_EQUAL(writing.replies, QStringList({ U("好的"), U("那周") }));
}

LUCKGRAM_TEST(AiAdvisorParseUntaggedTextIsTheReading) {
	const auto advice = Parse(U("我看不出你们的关系。\n能多说一点吗？\n"));
	LG_EQUAL(advice.read, U("我看不出你们的关系。\n能多说一点吗？"));
	LG_CHECK(advice.replies.isEmpty());
	LG_CHECK(advice.next.isEmpty());

	const auto word = Parse(U("READ: ok\nReplying late is fine\n"));
	LG_EQUAL(word.read, U("ok\nReplying late is fine"));
}

LUCKGRAM_TEST(AiAdvisorMemoryInRequestOnlyWhenOn) {
	const auto lines = std::vector<Line>{ In(5, "Alice", "hi") };
	const auto off = Request(lines, QString(), U("Me"), 60000, {
		false,
		U("old note"),
	});
	LG_CHECK(!off.contains(U("NOTE:")));
	LG_CHECK(!off.contains(U("old note")));

	const auto first = Request(lines, QString(), U("Me"), 60000, { true, {} });
	LG_CHECK(first.contains(U("NOTE: one line under 200 characters")));
	LG_CHECK(!first.contains(U("Your note from last time")));

	const auto again = Request(lines, U("想约她"), U("Me"), 60000, {
		true,
		U(" 大学同学，\n上周吵过一次 "),
	});
	LG_CHECK(again.contains(U("the messages win): 大学同学， 上周吵过一次\n\nMy note: 想约她")));
}

LUCKGRAM_TEST(AiAdvisorParseMemo) {
	const auto advice = Parse(U(
		"READ: ok\nREPLY: 好\nNEXT: 等\nNOTE: 大学同学，\n想修复关系\n"));
	LG_EQUAL(advice.next, U("等"));
	LG_EQUAL(advice.memo, U("大学同学， 想修复关系"));
	LG_CHECK(Parse(U("READ: ok\nNO")).memo.isEmpty());

	const auto longMemo = Parse(
		U("NOTE: ") + QString(kMaxMemoChars + 30, QChar('m')) + QChar('\n'));
	LG_EQUAL(int(longMemo.memo.size()), kMaxMemoChars + 1);
}

LUCKGRAM_TEST(AiAdvisorMemosPutFindForget) {
	auto memos = std::vector<Memo>();
	PutMemo(memos, { 5, U("a"), 100 });
	PutMemo(memos, { 6, U("b"), 200 });
	PutMemo(memos, { 5, U(" a2 "), 300 });
	LG_EQUAL(int(memos.size()), 2);
	LG_EQUAL(FindMemo(memos, 5), U("a2"));
	LG_EQUAL(FindMemo(memos, 6), U("b"));
	LG_CHECK(FindMemo(memos, 7).isEmpty());
	LG_EQUAL(memos.front().peerId, qint64(5));

	PutMemo(memos, { 6, U("  "), 400 });
	LG_EQUAL(int(memos.size()), 1);
	PutMemo(memos, { 0, U("no peer"), 500 });
	LG_EQUAL(int(memos.size()), 1);
}

LUCKGRAM_TEST(AiAdvisorMemosKeepTheNewest) {
	auto memos = std::vector<Memo>();
	for (auto i = 1; i <= kMaxMemos + 5; ++i) {
		PutMemo(memos, { qint64(i), QStringLiteral("m"), qint64(i) });
	}
	LG_EQUAL(int(memos.size()), kMaxMemos);
	LG_CHECK(FindMemo(memos, 1).isEmpty());
	LG_CHECK(FindMemo(memos, 5).isEmpty());
	LG_EQUAL(FindMemo(memos, 6), U("m"));
	LG_EQUAL(FindMemo(memos, kMaxMemos + 5), U("m"));
}

LUCKGRAM_TEST(AiAdvisorMemosRoundTrip) {
	auto memos = std::vector<Memo>();
	PutMemo(memos, { -1001234567890123LL, U("群里的同事"), 1797000000 });
	PutMemo(memos, { 7943234085LL, U("老同学 \"阿哲\""), 1797000100 });
	const auto parsed = ParseMemos(SerializeMemos(memos));
	LG_EQUAL(int(parsed.size()), 2);
	LG_CHECK(parsed == memos);
	LG_CHECK(ParseMemos(QByteArray()).empty());
	LG_CHECK(ParseMemos(QByteArray("not json")).empty());
	LG_CHECK(ParseMemos(QByteArray("{\"memos\":[{\"peer\":\"x\",\"text\":\"t\"}]}")).empty());
}

LUCKGRAM_TEST(AiAdvisorMenuOrderBetweenReplyAndPost) {
	LG_CHECK(kMenuOrder > 0);
	LG_CHECK(kMenuOrder < 10);
}
