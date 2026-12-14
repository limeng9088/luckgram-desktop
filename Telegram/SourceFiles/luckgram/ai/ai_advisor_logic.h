/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

// 狗头军师 in the ✦ menu: QtCore only (luckgram_tests).
//
// The advisor works by the goutoujunshi skill as published (ai_advisor_skill):
// its SKILL.md goes into every request word for word, a first request picks
// the 1–3 reference files the skill says to load for this problem, a second
// one answers with the skill's five steps. The only text of our own tells
// the model where it runs and which JSON carries the steps.
namespace Luckgram::AI::Advisor {

inline constexpr auto kContextMessages = 40;
inline constexpr auto kMaxMessageChars = 1000;
inline constexpr auto kMaxNoteChars = 1000;
inline constexpr auto kCandidates = 3;
inline constexpr auto kMaxFieldChars = 600;
inline constexpr auto kMaxTagChars = 12;
inline constexpr auto kMaxReferences = 3;

// The skill's own memory limits (长期记忆与关系档案.md).
inline constexpr auto kMaxProfileChars = 1500;
inline constexpr auto kMaxItemChars = 200;
inline constexpr auto kMaxEvents = 20;
inline constexpr auto kMaxHypotheses = 5;
inline constexpr auto kMaxPortraits = 200;

inline constexpr auto kMenuOrder = 5;

struct Line {
	qint64 senderId = 0;
	bool out = false;
	QString name;
	QString time;
	QString text;
};

struct Chat {
	QString transcript;
	int others = 0;
};

[[nodiscard]] Chat Transcript(
	const std::vector<Line> &lines,
	const QString &me,
	int maxChars);

// A dated turn of the relationship, as the chat or I said it.
struct Event {
	QString date;
	QString text;

	friend inline bool operator==(const Event &a, const Event &b) {
		return (a.date == b.date) && (a.text == b.text);
	}
};

// A reading of the person that may be wrong: never a fact.
struct Hypothesis {
	QString text;
	QString confidence;
	QString evidence;

	friend inline bool operator==(const Hypothesis &a, const Hypothesis &b) {
		return (a.text == b.text)
			&& (a.confidence == b.confidence)
			&& (a.evidence == b.evidence);
	}
};

// What the advisor keeps about one person, rewritten after each analysis.
struct Learned {
	QString stage;
	std::vector<Event> events;
	std::vector<Hypothesis> hypotheses;

	[[nodiscard]] bool empty() const {
		return stage.isEmpty() && events.empty() && hypotheses.empty();
	}
	friend inline bool operator==(const Learned &a, const Learned &b) {
		return (a.stage == b.stage)
			&& (a.events == b.events)
			&& (a.hypotheses == b.hypotheses);
	}
};

[[nodiscard]] Learned CleanLearned(Learned learned);
[[nodiscard]] QString LearnedText(const Learned &learned);

struct Portrait {
	qint64 peerId = 0;
	QString mine; // What I wrote about this person myself.
	Learned learned;
	Learned before; // One step of undo for the last automatic update.
	bool canUndo = false;
	QString change; // What the last update changed, one line.
	qint64 date = 0;

	[[nodiscard]] bool empty() const {
		return mine.isEmpty() && learned.empty();
	}
	friend inline bool operator==(const Portrait &a, const Portrait &b) {
		return (a.peerId == b.peerId)
			&& (a.mine == b.mine)
			&& (a.learned == b.learned)
			&& (a.before == b.before)
			&& (a.canUndo == b.canUndo)
			&& (a.change == b.change)
			&& (a.date == b.date);
	}
};

// Everything kept for one account.
struct Book {
	QString me; // What I wrote about myself, for every chat.
	std::vector<Portrait> portraits;

	friend inline bool operator==(const Book &a, const Book &b) {
		return (a.me == b.me) && (a.portraits == b.portraits);
	}
};

[[nodiscard]] QString CleanProfile(const QString &text);
[[nodiscard]] Portrait FindPortrait(const Book &book, qint64 peerId);
// An empty portrait removes the entry.
void PutPortrait(Book &book, Portrait portrait);
// The update from an analysis; the previous state becomes the undo step.
void Learn(Portrait &portrait, const Learned &learned, const QString &change);
void UndoLearn(Portrait &portrait);
[[nodiscard]] QByteArray SerializeBook(const Book &book);
[[nodiscard]] Book ParseBook(const QByteArray &data);

// What the requests say about the two of us.
struct Background {
	QString me;
	QString them;
	Learned learned;
	bool saved = false; // I agreed to keep it on this computer.
};

// Step one, the skill's 按需加载: which references this problem needs.
[[nodiscard]] QString RouteRequest(
	const std::vector<Line> &lines,
	const QString &note,
	const QString &me,
	int maxChars,
	const Background &background = Background());
// Paths of the bundled skill only, kMaxReferences at most.
[[nodiscard]] QStringList ParseRoute(const QString &text);

// Step two: the skill, the references, the answer.
[[nodiscard]] QString Request(
	const std::vector<Line> &lines,
	const QString &note,
	const QString &me,
	int maxChars,
	const Background &background = Background(),
	const QStringList &references = QStringList());

// One version of what to send (稳健／会撩／策略／强势).
struct Reply {
	QString tag;
	QString text;
	QString when;
	QString cost;
	QString next;

	friend inline bool operator==(const Reply &a, const Reply &b) {
		return (a.tag == b.tag)
			&& (a.text == b.text)
			&& (a.when == b.when)
			&& (a.cost == b.cost)
			&& (a.next == b.next);
	}
};

// The skill's five steps.
struct Advice {
	QString alert;
	QString feeling; // 1 情绪落地
	QStringList facts; // 2 事实拆分
	QStringList guesses;
	QStringList unknowns;
	QString judgment; // 3 利益判断
	QString pick; // 4 明确建议
	QStringList reasons;
	std::vector<Reply> replies;
	QString action; // 5 行动收束
	QString window;
	QString signal;
	QStringList questions;
	bool hasLearned = false;
	Learned learned;
	QString change;

	friend inline bool operator==(const Advice &a, const Advice &b) {
		return (a.alert == b.alert)
			&& (a.feeling == b.feeling)
			&& (a.facts == b.facts)
			&& (a.guesses == b.guesses)
			&& (a.unknowns == b.unknowns)
			&& (a.judgment == b.judgment)
			&& (a.pick == b.pick)
			&& (a.reasons == b.reasons)
			&& (a.replies == b.replies)
			&& (a.action == b.action)
			&& (a.window == b.window)
			&& (a.signal == b.signal)
			&& (a.questions == b.questions)
			&& (a.hasLearned == b.hasLearned)
			&& (a.learned == b.learned)
			&& (a.change == b.change);
	}
};

// The whole answer is one JSON object; other text becomes the advice.
[[nodiscard]] Advice Parse(const QString &text);
[[nodiscard]] QString Describe(const Advice &advice);

} // namespace Luckgram::AI::Advisor
