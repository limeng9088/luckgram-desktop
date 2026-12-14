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

struct Advice {
	QString alert;
	QString read;
	QStringList replies;
	QString next;
	QString memo;

	friend inline bool operator==(const Advice &a, const Advice &b) {
		return (a.alert == b.alert)
			&& (a.read == b.read)
			&& (a.replies == b.replies)
			&& (a.next == b.next)
			&& (a.memo == b.memo);
	}
};

[[nodiscard]] Advice Parse(const QString &text);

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
