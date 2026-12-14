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
	LG_CHECK(withNote.startsWith(U("你是我的关系军师")));
	LG_CHECK(withNote.contains(U("「我」是我")));
	LG_CHECK(withNote.contains(U("Alice: 周六有空吗\n我: 有")));
	LG_CHECK(withNote.contains(U("只输出一个 JSON 对象")));
	LG_CHECK(withNote.contains(U("\"replies\"")));
	LG_CHECK(withNote.contains(U("简体中文")));
	LG_CHECK(!withNote.contains(U("多人群聊")));
	LG_CHECK(!withNote.contains(U("%1")));
	LG_CHECK(!withNote.contains(U("\"note\"")));
	LG_CHECK(withNote.endsWith(U("我的备注：我想约她看展")));

	const auto noNote = Request({}, U(" \n "), U("Me"), 60000);
	LG_CHECK(noNote.contains(U("聊天（从旧到新）：\n（没有消息）")));
	LG_CHECK(noNote.endsWith(U("我可以怎么回。")));

	const auto group = Request(
		{ In(5, "A", "x"), In(6, "B", "y") },
		QString(),
		U("Me"),
		60000);
	LG_CHECK(group.contains(U("这是多人群聊：")));
	LG_CHECK(group.contains(U("先看最后一条是谁发的")));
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
		"{\"alert\":\"\",\"intent\":\"可能想先缓一缓。\",\"confidence\":62,"
		"\"basis\":\"这周有点忙\",\"strategy\":\"降压\","
		"\"advice\":\"先接住安排，\\n这轮不追问时间。\","
		"\"feeling\":\"拿不准很正常。\","
		"\"facts\":[\"你提了周六看展\",\"对方说这周忙\",\"三\",\"四\"],"
		"\"guesses\":[\"可能确实忙\"],\"unknowns\":[],"
		"\"stop\":\"下周仍不给时间就先停。\","
		"\"replies\":[{\"text\":\"好，那你先忙\",\"why\":\"不施压\",\"cost\":\"主动权在对方\","
		"\"tag\":\"稳妥\"},"
		"\"等你忙完再约\",{\"text\":\"  \"},{\"text\":\"三\"},{\"text\":\"四\"}]}"));
	auto expected = Advice();
	expected.intent = U("可能想先缓一缓。");
	expected.confidence = 62;
	expected.basis = U("这周有点忙");
	expected.strategy = U("降压");
	expected.advice = U("先接住安排， 这轮不追问时间。");
	expected.feeling = U("拿不准很正常。");
	expected.facts = QStringList{ U("你提了周六看展"), U("对方说这周忙"), U("三") };
	expected.guesses = QStringList{ U("可能确实忙") };
	expected.stop = U("下周仍不给时间就先停。");
	expected.replies = {
		{ U("好，那你先忙"), U("不施压"), U("主动权在对方"), U("稳妥") },
		{ U("等你忙完再约"), QString(), QString(), QString() },
		{ U("三"), QString(), QString(), QString() },
	};
	LG_EQUAL(Describe(advice), Describe(expected));
	LG_CHECK(advice == expected);
	LG_CHECK(HasDetails(advice));
}

LUCKGRAM_TEST(AiAdvisorParseFencedAnswerAndAlert) {
	const auto advice = Parse(U(
		"好的，这是分析：\n```json\n{\"alert\": \"这像投资骗局，先别转账。\", "
		"\"intent\": \"引导你投资\", \"confidence\": \"85%\", \"replies\": []}\n```\n"));
	LG_EQUAL(advice.alert, U("这像投资骗局，先别转账。"));
	LG_EQUAL(advice.intent, U("引导你投资"));
	LG_EQUAL(advice.confidence, 85);
	LG_CHECK(advice.replies.empty());
	LG_CHECK(!HasDetails(advice));
}

LUCKGRAM_TEST(AiAdvisorParseConfidenceForms) {
	LG_EQUAL(Parse(U("{\"confidence\":0.7}")).confidence, 70);
	LG_EQUAL(Parse(U("{\"confidence\":100}")).confidence, 100);
	LG_EQUAL(Parse(U("{\"confidence\":250}")).confidence, -1);
	LG_EQUAL(Parse(U("{\"confidence\":\"高\"}")).confidence, -1);
	LG_EQUAL(Parse(U("{\"intent\":\"x\"}")).confidence, -1);
}

LUCKGRAM_TEST(AiAdvisorParseOtherTextIsTheAdvice) {
	LG_CHECK(Parse(QString()) == Advice());
	const auto advice = Parse(U(" 我看不出你们的关系。\n能多说一点吗？\n"));
	LG_EQUAL(advice.advice, U("我看不出你们的关系。\n能多说一点吗？"));
	LG_CHECK(advice.replies.empty());
	LG_EQUAL(Parse(U("{\"intent\": \"没写完")).advice, U("{\"intent\": \"没写完"));
}

LUCKGRAM_TEST(AiAdvisorMemoryInRequestOnlyWhenOn) {
	const auto lines = std::vector<Line>{ In(5, "Alice", "hi") };
	const auto off = Request(lines, QString(), U("Me"), 60000, {
		false,
		U("old note"),
	});
	LG_CHECK(!off.contains(U("\"note\"")));
	LG_CHECK(!off.contains(U("old note")));

	const auto first = Request(lines, QString(), U("Me"), 60000, { true, {} });
	LG_CHECK(first.contains(U("\"note\": \"留给下次的一句话")));
	LG_CHECK(!first.contains(U("你上次留的备注")));

	const auto again = Request(lines, U("想约她"), U("Me"), 60000, {
		true,
		U(" 大学同学，\n上周吵过一次 "),
	});
	LG_CHECK(again.contains(U("以聊天为准）：大学同学， 上周吵过一次\n\n我的备注：想约她")));
}

LUCKGRAM_TEST(AiAdvisorParseMemo) {
	const auto advice = Parse(U(
		"{\"intent\":\"ok\",\"note\":\"大学同学，\\n想修复关系\"}"));
	LG_EQUAL(advice.memo, U("大学同学， 想修复关系"));
	LG_CHECK(Parse(U("{\"intent\":\"ok\"}")).memo.isEmpty());

	const auto longMemo = Parse(
		U("{\"note\":\"") + QString(kMaxMemoChars + 30, QChar('m')) + U("\"}"));
	LG_EQUAL(int(longMemo.memo.size()), kMaxMemoChars + 1);
}

LUCKGRAM_TEST(AiAdvisorRewriteRequestAndReplies) {
	auto accepted = Advice();
	accepted.intent = U("想先缓一缓");
	accepted.strategy = U("降压");
	accepted.advice = U("不追问时间。");
	accepted.replies = { { U("好，那你先忙"), U("w"), U("c"), QString() }, { U("说\"好\""), QString(), QString(), QString() } };
	const auto request = RewriteRequest(
		{ In(5, "Alice", "这周忙"), Out("行吧") },
		U("我"),
		60000,
		accepted);
	LG_CHECK(request.contains(U("更像我本人")));
	LG_CHECK(request.contains(U("Alice: 这周忙\n我: 行吧")));
	LG_CHECK(request.contains(U("已接受的判断：想先缓一缓\n做法：降压。不追问时间。")));
	LG_CHECK(request.endsWith(U("现在的候选：[\"好，那你先忙\",\"说\\\"好\\\"\"]")));

	const auto replies = ParseReplies(U(
		"```\n{\"replies\":[{\"text\":\"行，你先忙\",\"why\":\"像你\",\"cost\":\"无\"},"
		"{\"text\":\"\"}]}\n```"));
	LG_EQUAL(int(replies.size()), 1);
	LG_EQUAL(replies[0].text, U("行，你先忙"));
	LG_EQUAL(replies[0].why, U("像你"));
	LG_CHECK(ParseReplies(U("改不了")).empty());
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
