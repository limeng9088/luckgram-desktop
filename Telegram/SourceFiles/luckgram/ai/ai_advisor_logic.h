/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

// Relationship advisor in the ✦ menu: QtCore only (luckgram_tests).
namespace Luckgram::AI::Advisor {

inline constexpr auto kContextMessages = 40;
inline constexpr auto kMaxMessageChars = 1000;
inline constexpr auto kMaxNoteChars = 1000;
inline constexpr auto kCandidates = 3;
inline constexpr auto kMaxMemoChars = 200;
inline constexpr auto kMaxMemos = 200;
inline constexpr auto kMaxFieldChars = 300;
inline constexpr auto kMaxStrategyChars = 12;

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

struct Memory {
	bool on = false;
	QString previous;
};

[[nodiscard]] QString Request(
	const std::vector<Line> &lines,
	const QString &note,
	const QString &me,
	int maxChars,
	const Memory &memory = Memory());

struct Reply {
	QString text;
	QString why;
	QString cost;
	QString tag; // Its manner in a couple of words.

	friend inline bool operator==(const Reply &a, const Reply &b) {
		return (a.text == b.text)
			&& (a.why == b.why)
			&& (a.cost == b.cost)
			&& (a.tag == b.tag);
	}
};

struct Advice {
	QString alert;
	QString intent;
	int confidence = -1; // 0..100, the model's own estimate; -1 = none.
	QString basis;
	QString strategy;
	QString advice;
	QString feeling;
	QStringList facts;
	QStringList guesses;
	QStringList unknowns;
	QString stop;
	std::vector<Reply> replies;
	QString memo;

	friend inline bool operator==(const Advice &a, const Advice &b) {
		return (a.alert == b.alert)
			&& (a.intent == b.intent)
			&& (a.confidence == b.confidence)
			&& (a.basis == b.basis)
			&& (a.strategy == b.strategy)
			&& (a.advice == b.advice)
			&& (a.feeling == b.feeling)
			&& (a.facts == b.facts)
			&& (a.guesses == b.guesses)
			&& (a.unknowns == b.unknowns)
			&& (a.stop == b.stop)
			&& (a.replies == b.replies)
			&& (a.memo == b.memo);
	}
};

// The whole answer is one JSON object; other text becomes the advice.
[[nodiscard]] Advice Parse(const QString &text);

// "更像我一点": the same analysis, the replies written again in my voice.
[[nodiscard]] QString RewriteRequest(
	const std::vector<Line> &lines,
	const QString &me,
	int maxChars,
	const Advice &accepted);
[[nodiscard]] std::vector<Reply> ParseReplies(const QString &text);

[[nodiscard]] bool HasDetails(const Advice &advice);
[[nodiscard]] QString Describe(const Advice &advice);

struct Memo {
	qint64 peerId = 0;
	QString text;
	qint64 date = 0;

	friend inline bool operator==(const Memo &a, const Memo &b) {
		return (a.peerId == b.peerId)
			&& (a.text == b.text)
			&& (a.date == b.date);
	}
};

[[nodiscard]] QString CleanMemo(const QString &text);
[[nodiscard]] QString FindMemo(const std::vector<Memo> &memos, qint64 peerId);
void PutMemo(std::vector<Memo> &memos, Memo memo);
[[nodiscard]] QByteArray SerializeMemos(const std::vector<Memo> &memos);
[[nodiscard]] std::vector<Memo> ParseMemos(const QByteArray &data);

} // namespace Luckgram::AI::Advisor
