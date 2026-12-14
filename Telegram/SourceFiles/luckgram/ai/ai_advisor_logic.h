/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

// Relationship advisor in the ✦ menu: QtCore only (luckgram_tests).
namespace Luckgram::AI::Advisor {

inline constexpr auto kContextMessages = 40;
inline constexpr auto kMaxMessageChars = 1000;
inline constexpr auto kMaxNoteChars = 1000;
inline constexpr auto kCandidates = 3;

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

[[nodiscard]] QString Request(
	const std::vector<Line> &lines,
	const QString &note,
	const QString &me,
	int maxChars);

struct Advice {
	QString alert;
	QString read;
	QStringList replies;
	QString next;

	friend inline bool operator==(const Advice &a, const Advice &b) {
		return (a.alert == b.alert)
			&& (a.read == b.read)
			&& (a.replies == b.replies)
			&& (a.next == b.next);
	}
};

[[nodiscard]] Advice Parse(const QString &text);

[[nodiscard]] QString Describe(const Advice &advice);

} // namespace Luckgram::AI::Advisor
