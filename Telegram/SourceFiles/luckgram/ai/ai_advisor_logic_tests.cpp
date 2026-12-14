/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/tests/luckgram_test.h"
#include "luckgram/ai/ai_advisor_logic.h"
#include "luckgram/ai/ai_advisor_skill.h"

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

LUCKGRAM_TEST(AiAdvisorSkillIsBundledWhole) {
	const auto skill = Skill::Instructions();
	LG_CHECK(skill.startsWith(U("# 狗头军师")));
	LG_CHECK(skill.contains(U("## 每次分析")));
	LG_CHECK(skill.contains(U("## 按需加载")));
	LG_CHECK(skill.contains(U("## 安全边界")));
	const auto paths = Skill::Paths();
	LG_CHECK(paths.size() >= 40);
	for (const auto &path : paths) {
		LG_CHECK(path.startsWith(U("references/")));
		LG_CHECK(Skill::Text(path).size() > 200);
	}
	LG_CHECK(paths.contains(U("references/knowledge/07-沟通冲突与修复.md")));
	LG_CHECK(Skill::Text(U("references/nothing.md")).isEmpty());
	LG_CHECK(Skill::License().startsWith(U("MIT License")));
	LG_CHECK(Skill::License().contains(U("Copyright (c)")));
	LG_CHECK(Skill::License().contains(U("Permission is hereby granted")));
}

LUCKGRAM_TEST(AiAdvisorRouteRequestAndAnswer) {
	const auto lines = std::vector<Line>{ In(5, "Alice", "周六有空吗"), Out("有") };
	const auto request = RouteRequest(lines, U(" 想约她 "), U("我"), 60000);
	LG_CHECK(request.contains(Skill::Instructions()));
	LG_CHECK(request.contains(U("references/practical/实战话术编排器：从一句回复到后续分支.md")));
	LG_CHECK(request.contains(U("Alice: 周六有空吗\n我: 有")));
	LG_CHECK(request.contains(U("用户备注 =====\n想约她")));
	LG_CHECK(request.contains(U("{\"files\"")));
	LG_CHECK(!request.contains(U("%1")));
	LG_CHECK(!request.contains(U("多人群聊")));
	// Only the list of files, not their texts.
	LG_CHECK(!request.contains(Skill::Text(U("references/knowledge/07-沟通冲突与修复.md"))));

	const auto files = ParseRoute(U(
		"```json\n{\"files\": [\"references/knowledge/07-沟通冲突与修复.md\", "
		"\"03-依恋理论与情绪调节.md\", \"references/knowledge/07-沟通冲突与修复.md\", "
		"\"references/secret.md\", \"\", "
		"\"references/practical/长期记忆与关系档案.md\", "
		"\"references/knowledge/04-MBTI人格与匹配.md\", "
		"\"references/knowledge/09-在线约会与数字关系.md\"]}\n```"));
	LG_EQUAL(files.join(QChar('|')), U(
		"references/knowledge/07-沟通冲突与修复.md|"
		"references/knowledge/03-依恋理论与情绪调节.md|"
		"references/knowledge/04-MBTI人格与匹配.md"));
	LG_CHECK(ParseRoute(U("不知道")).isEmpty());
	LG_CHECK(ParseRoute(U("{\"files\": \"x\"}")).isEmpty());
}

LUCKGRAM_TEST(AiAdvisorRequestCarriesTheSkillAndReferences) {
	const auto lines = std::vector<Line>{ In(5, "Alice", "周六有空吗"), Out("有") };
	const auto conflict = U("references/knowledge/07-沟通冲突与修复.md");
	const auto memory = U("references/practical/长期记忆与关系档案.md");
	const auto request = Request(
		lines,
		U("  我想约她看展 "),
		U("我"),
		60000,
		Background(),
		{ conflict, U("references/unknown.md") });
	LG_CHECK(request.startsWith(U("下面是开源技能「狗头军师」的完整说明")));
	LG_CHECK(request.contains(Skill::Instructions()));
	LG_CHECK(request.contains(Skill::Text(conflict)));
	LG_CHECK(request.contains(Skill::Text(memory)));
	LG_CHECK(!request.contains(U("references/unknown.md")));
	LG_CHECK(request.contains(U("用户是「我」")));
	LG_CHECK(request.contains(U("Alice: 周六有空吗\n我: 有")));
	LG_CHECK(request.contains(U("\"replies\"")));
	LG_CHECK(request.contains(U("\"portrait\"")));
	LG_CHECK(request.contains(U("用户自述：（空）")));
	LG_CHECK(request.contains(U("还没有同意保存")));
	LG_CHECK(!request.contains(U("多人群聊")));
	LG_CHECK(!request.contains(U("%1")));
	LG_CHECK(!request.contains(U("%2")));
	LG_CHECK(request.endsWith(U("用户备注 =====\n我想约她看展")));

	const auto empty = Request({}, U(" \n "), U("Me"), 60000);
	LG_CHECK(empty.contains(U("聊天记录（从旧到新）=====\n（没有消息）")));
	LG_CHECK(empty.endsWith(U("（没有写）")));

	const auto group = Request(
		{ In(5, "A", "x"), In(6, "B", "y") },
		QString(),
		U("Me"),
		60000);
	LG_CHECK(group.contains(U("这是多人群聊")));
}

LUCKGRAM_TEST(AiAdvisorRequestCarriesTheProfile) {
	auto background = Background();
	background.me = U("  INFJ，慢热  ");
	background.them = U("同事，认识半年");
	background.learned.stage = U("暧昧");
	background.learned.events = { { U("12-01"), U("一起看了展") } };
	background.learned.hypotheses = { { U("回复慢但会兑现"), U("中"), U("两次都按时到") } };
	background.saved = true;
	const auto request = Request({}, QString(), U("我"), 60000, background);
	LG_CHECK(request.contains(U("用户自述：INFJ，慢热\n")));
	LG_CHECK(request.contains(U("用户对对象的补充：同事，认识半年\n")));
	LG_CHECK(request.contains(U(
		"已记录的画像：\n阶段：暧昧\n事件：12-01 一起看了展\n"
		"暂定判断：回复慢但会兑现（把握：中） 依据：两次都按时到")));
	LG_CHECK(request.contains(U("用户已同意在本机保存档案")));
	LG_CHECK(RouteRequest({}, QString(), U("我"), 60000, background).contains(
		U("用户自述：INFJ，慢热\n")));
}

LUCKGRAM_TEST(AiAdvisorRequestStaysWithinTheInputLimit) {
	auto lines = std::vector<Line>();
	for (auto i = 0; i != kContextMessages; ++i) {
		auto line = In(5, "Bob", "");
		line.text = QString(kMaxMessageChars, QChar('z'));
		lines.push_back(line);
	}
	const auto note = QString(kMaxNoteChars * 3, QChar('n'));
	auto background = Background();
	background.me = QString(kMaxProfileChars * 2, QChar('p'));
	const auto references = QStringList{
		U("references/knowledge/19-核心书单与论文索引.md"),
		U("references/knowledge/20-经典社交体系的机制、证据与风险边界.md"),
		U("references/practical/提升表达逻辑性：从混乱到清晰的实用指南.md"),
	};
	for (const auto limit : { 14000, 20000, 60000 }) {
		const auto request = Request(
			lines,
			note,
			U("Me"),
			limit,
			background,
			references);
		LG_CHECK(int(request.size()) <= limit);
		LG_CHECK(request.contains(Skill::Instructions()));
		LG_CHECK(request.contains(U("Bob: zzz")));
		const auto route = RouteRequest(lines, note, U("Me"), limit, background);
		LG_CHECK(int(route.size()) <= limit);
	}
	const auto all = Request(lines, note, U("Me"), 60000, background, references);
	for (const auto &path : references) {
		LG_CHECK(all.contains(Skill::Text(path)));
	}
	// A small limit drops references, never the skill.
	const auto small = Request(lines, note, U("Me"), 14000, background, references);
	LG_CHECK(!small.contains(Skill::Text(references.back())));
}

LUCKGRAM_TEST(AiAdvisorParseFullAnswer) {
	const auto advice = Parse(U(
		"{\"alert\":\"\",\"feeling\":\"拿不准很正常。\\n先别急。\","
		"\"facts\":[\"你提了周六看展\",\"对方说这周忙\"],"
		"\"guesses\":[\"可能确实忙\"],\"unknowns\":[],"
		"\"judgment\":\"投入大致对等。\",\"pick\":\"先接住，不追问时间。\","
		"\"reasons\":[\"不施压\",\"留余地\",\"三\",\"四\",\"五\"],"
		"\"replies\":[{\"tag\":\"稳健\",\"text\":\"好，那你先忙\",\"when\":\"现在\","
		"\"cost\":\"主动权在对方\",\"next\":\"积极就约下周\"},"
		"\"等你忙完再约\",{\"text\":\"  \"},{\"text\":\"三\"},{\"text\":\"四\"}],"
		"\"action\":\"发第一条\",\"window\":\"下周仍不给时间就先停。\","
		"\"signal\":\"对方主动提时间\",\"questions\":[\"你们见过几次\"],"
		"\"portrait\":{\"stage\":\"暧昧\",\"events\":[{\"date\":\"12-01\",\"text\":\"提了看展\"}],"
		"\"hypotheses\":[{\"text\":\"慢热\",\"confidence\":\"低\",\"evidence\":\"回复短\"}]},"
		"\"change\":\"阶段记为暧昧\"}"));
	auto expected = Advice();
	expected.feeling = U("拿不准很正常。 先别急。");
	expected.facts = QStringList{ U("你提了周六看展"), U("对方说这周忙") };
	expected.guesses = QStringList{ U("可能确实忙") };
	expected.judgment = U("投入大致对等。");
	expected.pick = U("先接住，不追问时间。");
	expected.reasons = QStringList{ U("不施压"), U("留余地"), U("三"), U("四") };
	expected.replies = {
		{ U("稳健"), U("好，那你先忙"), U("现在"), U("主动权在对方"), U("积极就约下周") },
		{ QString(), U("等你忙完再约"), QString(), QString(), QString() },
		{ QString(), U("三"), QString(), QString(), QString() },
	};
	expected.action = U("发第一条");
	expected.window = U("下周仍不给时间就先停。");
	expected.signal = U("对方主动提时间");
	expected.questions = QStringList{ U("你们见过几次") };
	expected.hasLearned = true;
	expected.learned.stage = U("暧昧");
	expected.learned.events = { { U("12-01"), U("提了看展") } };
	expected.learned.hypotheses = { { U("慢热"), U("低"), U("回复短") } };
	expected.change = U("阶段记为暧昧");
	LG_EQUAL(Describe(advice), Describe(expected));
	LG_CHECK(advice == expected);
}

LUCKGRAM_TEST(AiAdvisorParseFencedAnswerAndAlert) {
	const auto advice = Parse(U(
		"好的，这是分析：\n```json\n{\"alert\": \"这像投资骗局，先别转账。\", "
		"\"pick\": \"先停\", \"replies\": []}\n```\n"));
	LG_EQUAL(advice.alert, U("这像投资骗局，先别转账。"));
	LG_EQUAL(advice.pick, U("先停"));
	LG_CHECK(advice.replies.empty());
	LG_CHECK(!advice.hasLearned);
}

LUCKGRAM_TEST(AiAdvisorParseOtherTextIsTheAdvice) {
	const auto advice = Parse(U("  我觉得可以先等等。 "));
	LG_EQUAL(advice.pick, U("我觉得可以先等等。"));
	LG_CHECK(advice.replies.empty());
	LG_CHECK(Parse(QString()) == Advice());
	LG_CHECK(Parse(U("{broken")).pick == U("{broken"));
}

LUCKGRAM_TEST(AiAdvisorLearnedIsBounded) {
	auto learned = Learned();
	learned.stage = QString(kMaxItemChars * 2, QChar('s'));
	for (auto i = 0; i != kMaxEvents + 5; ++i) {
		learned.events.push_back({ U("12-01"), QStringLiteral("e%1").arg(i) });
	}
	learned.events.push_back({ U("12-02"), U("   ") });
	for (auto i = 0; i != kMaxHypotheses + 3; ++i) {
		learned.hypotheses.push_back({ QStringLiteral("h%1").arg(i), U("中"), QString(kMaxItemChars * 2, QChar('v')) });
	}
	const auto clean = CleanLearned(learned);
	LG_EQUAL(int(clean.stage.size()), kMaxItemChars + 1);
	LG_EQUAL(int(clean.events.size()), kMaxEvents);
	LG_EQUAL(int(clean.hypotheses.size()), kMaxHypotheses);
	LG_EQUAL(int(clean.hypotheses.front().evidence.size()), kMaxItemChars + 1);
	LG_CHECK(CleanLearned(Learned()).empty());
	LG_CHECK(LearnedText(Learned()).isEmpty());
}

LUCKGRAM_TEST(AiAdvisorLearnAndUndo) {
	auto portrait = Portrait();
	portrait.peerId = 7;
	auto first = Learned();
	first.stage = U("刚认识");
	Learn(portrait, first, U("记下阶段"));
	LG_CHECK(portrait.learned == first);
	LG_CHECK(portrait.canUndo);
	LG_EQUAL(portrait.change, U("记下阶段"));

	// Nothing new: no update, the undo step stays.
	Learn(portrait, first, U("没变"));
	LG_EQUAL(portrait.change, U("记下阶段"));
	LG_CHECK(portrait.before.empty());

	auto second = first;
	second.events = { { U("12-03"), U("一起吃饭") } };
	Learn(portrait, second, U("加了一次吃饭"));
	LG_CHECK(portrait.learned == second);
	LG_CHECK(portrait.before == first);

	UndoLearn(portrait);
	LG_CHECK(portrait.learned == first);
	LG_CHECK(!portrait.canUndo);
	LG_CHECK(portrait.change.isEmpty());
	UndoLearn(portrait);
	LG_CHECK(portrait.learned == first);
}

LUCKGRAM_TEST(AiAdvisorBookRoundTrip) {
	auto book = Book();
	book.me = U("INFJ");
	auto a = Portrait();
	a.peerId = 5;
	a.mine = U("  同事  ");
	a.date = 100;
	Learned stage;
	stage.stage = U("暧昧");
	Learn(a, stage, U("记下阶段"));
	PutPortrait(book, a);
	auto b = Portrait();
	b.peerId = -1001234567890;
	b.learned.hypotheses = { { U("慢热"), U("低"), U("回复短") } };
	b.date = 200;
	PutPortrait(book, b);
	LG_EQUAL(int(book.portraits.size()), 2);
	LG_EQUAL(book.portraits.front().peerId, qint64(-1001234567890));
	LG_EQUAL(FindPortrait(book, 5).mine, U("同事"));
	LG_CHECK(FindPortrait(book, 9).empty());
	LG_EQUAL(FindPortrait(book, 9).peerId, qint64(9));

	const auto restored = ParseBook(SerializeBook(book));
	LG_CHECK(restored == book);
	LG_CHECK(FindPortrait(restored, 5).canUndo);
	LG_CHECK(!FindPortrait(restored, -1001234567890).canUndo);

	// An empty portrait removes the entry.
	auto gone = FindPortrait(book, 5);
	gone.mine = QString();
	gone.learned = Learned();
	PutPortrait(book, gone);
	LG_EQUAL(int(book.portraits.size()), 1);

	LG_CHECK(ParseBook(QByteArray()) == Book());
	LG_CHECK(ParseBook("not json") == Book());
	LG_CHECK(ParseBook("{\"list\":[{\"peer\":\"0\",\"mine\":\"x\"}]}") == Book());
}

LUCKGRAM_TEST(AiAdvisorBookKeepsTheNewest) {
	auto book = Book();
	for (auto i = 1; i <= kMaxPortraits + 5; ++i) {
		auto portrait = Portrait();
		portrait.peerId = i;
		portrait.mine = U("x");
		portrait.date = i;
		PutPortrait(book, portrait);
	}
	LG_EQUAL(int(book.portraits.size()), kMaxPortraits);
	LG_CHECK(FindPortrait(book, 1).empty());
	LG_CHECK(!FindPortrait(book, kMaxPortraits + 5).empty());
}
