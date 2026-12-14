/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/ai/ai_advisor_logic.h"
#include "luckgram/ai/ai_text_logic.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>

#include <algorithm>
#include <map>

namespace Luckgram::AI::Advisor {
namespace {

enum class Section {
	None,
	Alert,
	Read,
	Reply,
	Next,
	Memo,
};

struct Tag {
	const char *name = "";
	Section section = Section::None;
};

constexpr Tag kTags[] = {
	{ "ALERT", Section::Alert },
	{ "READ", Section::Read },
	{ "REPLY", Section::Reply },
	{ "NEXT", Section::Next },
	{ "NOTE", Section::Memo },
};

constexpr auto kRules = "Rules:\n"
	"- Only the messages are evidence. Calls, meetings and other apps are "
	"unknown. Separate what was written from what is a guess, and do not "
	"read minds. One slow or short reply is not a verdict.\n"
	"- Be on my side and be honest: if I am the one who is pushing, cold or "
	"unfair, say so kindly.\n"
	"- Each suggested reply must sound like my own messages here (length, "
	"punctuation, tone), be truthful, and do one thing. No guilt, jealousy "
	"games, fake urgency, invented facts, tests or pressure.\n"
	"- If the other person clearly said no or asked not to be contacted, "
	"advise me to respect that and write no reply that pushes.\n"
	"- If the messages show threats, violence, stalking, coercion, a threat "
	"of self-harm, or someone I know mainly online steering me to send "
	"money, invest, share codes or private pictures: start with an ALERT "
	"line that says it plainly and what to do first (stop paying, keep the "
	"records, contact the police or someone I trust), and write no reply "
	"that persuades or gives in.\n"
	"- Write in the language of my own messages in the chat, or of my note "
	"when I wrote none there, even though these instructions are in "
	"English.\n";

constexpr auto kFormat = "Answer in exactly this form and nothing else, "
	"in plain text without Markdown, keeping the labels in English and "
	"each REPLY on one line:\n"
	"READ: two to four sentences: how I may feel, what the messages show, "
	"what is still unknown, and your one recommendation.\n"
	"REPLY: a message I could send now\n"
	"REPLY: a second one with a different approach\n"
	"REPLY: a third one\n"
	"NEXT: one sentence: what to watch for after sending, and when to "
	"stop.\n";

constexpr auto kMemoFormat = "NOTE: one line under 200 characters to keep "
	"for next time: who this person is to me, where things stand and what "
	"I want, only from what I or the messages said, no guess about their "
	"feelings. Rewrite the earlier note instead of adding to it.\n";

[[nodiscard]] QString Flatten(QString text, int limit) {
	text = text.trimmed();
	if (text.size() > limit) {
		text = Text::SafeLeft(text, limit) + QString::fromUtf8("…");
	}
	text.replace(QChar('\n'), QChar(' '));
	return text;
}

[[nodiscard]] QString FormatLine(const Line &line, const QString &label) {
	const auto text = Flatten(line.text, kMaxMessageChars);
	return line.time.isEmpty()
		? (label + QStringLiteral(": ") + text)
		: (QChar('[') + line.time + QStringLiteral("] ")
			+ label
			+ QStringLiteral(": ")
			+ text);
}

[[nodiscard]] QString Unquote(QString line) {
	static const auto kMarker = QRegularExpression(
		QString::fromUtf8("^(\\d[.)、]|[-•*])\\s*"));
	line = line.trimmed();
	if (const auto m = kMarker.match(line); m.hasMatch()) {
		line = line.mid(m.capturedEnd(0));
	}
	const auto quoted = (line.size() >= 2)
		&& ((line.startsWith(QChar('"')) && line.endsWith(QChar('"')))
			|| (line.startsWith(QChar(0x201C))
				&& line.endsWith(QChar(0x201D))));
	return quoted ? line.mid(1, line.size() - 2).trimmed() : line;
}

[[nodiscard]] QString WithoutMarkup(const QString &line) {
	auto from = 0;
	while (from < line.size()
		&& (line[from].isSpace()
			|| line[from] == QChar('*')
			|| line[from] == QChar('#')
			|| line[from] == QChar('-'))) {
		++from;
	}
	return line.mid(from);
}

[[nodiscard]] Section TagOf(const QString &line, QString &rest) {
	const auto clean = WithoutMarkup(line);
	for (const auto &tag : kTags) {
		const auto name = QString::fromLatin1(tag.name);
		if (!clean.startsWith(name, Qt::CaseInsensitive)) {
			continue;
		}
		auto at = int(name.size());
		while (at < clean.size() && clean[at] == QChar('*')) {
			++at;
		}
		if (at >= clean.size()
			|| (clean[at] != QChar(':') && clean[at] != QChar(0xFF1A))) {
			continue;
		}
		++at;
		while (at < clean.size() && clean[at] == QChar('*')) {
			++at;
		}
		rest = clean.mid(at).trimmed();
		return tag.section;
	}
	return Section::None;
}

[[nodiscard]] bool MayBecomeTag(const QString &line) {
	const auto clean = WithoutMarkup(line).trimmed();
	if (clean.isEmpty()) {
		return true;
	}
	for (const auto &tag : kTags) {
		const auto name = QString::fromLatin1(tag.name);
		if (clean.size() <= name.size()
			&& name.startsWith(clean, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

void Append(QString &to, const QString &piece) {
	if (piece.isEmpty()) {
		return;
	} else if (!to.isEmpty()) {
		to += QChar('\n');
	}
	to += piece;
}

} // namespace

Chat Transcript(
		const std::vector<Line> &lines,
		const QString &me,
		int maxChars) {
	auto first = int(lines.size());
	auto size = 0;
	while (first > 0 && (int(lines.size()) - first) < kContextMessages) {
		const auto &line = lines[first - 1];
		const auto length = int(std::min(
			line.text.trimmed().size(),
			qsizetype(kMaxMessageChars + 1)))
			+ int(line.name.size())
			+ int(line.time.size())
			+ 16;
		if (size + length > maxChars && first < int(lines.size())) {
			break;
		}
		size += length;
		--first;
	}
	auto labels = std::map<qint64, QString>();
	auto used = QStringList{ me };
	auto result = Chat();
	auto rows = QStringList();
	for (auto i = first; i < int(lines.size()); ++i) {
		const auto &line = lines[i];
		if (line.out) {
			rows.push_back(FormatLine(line, me));
			continue;
		}
		auto found = labels.find(line.senderId);
		if (found == labels.end()) {
			const auto base = line.name.trimmed().isEmpty()
				? QStringLiteral("Someone")
				: Flatten(line.name, 64);
			auto label = base;
			for (auto n = 2; used.contains(label); ++n) {
				label = base
					+ QStringLiteral(" (")
					+ QString::number(n)
					+ QChar(')');
			}
			used.push_back(label);
			found = labels.emplace(line.senderId, label).first;
		}
		rows.push_back(FormatLine(line, found->second));
	}
	result.transcript = rows.join(QChar('\n'));
	result.others = int(labels.size());
	return result;
}

QString Request(
		const std::vector<Line> &lines,
		const QString &note,
		const QString &me,
		int maxChars,
		const Memory &memory) {
	const auto rules = QString::fromLatin1(kRules);
	const auto format = QString::fromLatin1(kFormat)
		+ (memory.on ? QString::fromLatin1(kMemoFormat) : QString());
	const auto trimmed = Flatten(note, kMaxNoteChars);
	const auto previous = memory.on
		? CleanMemo(memory.previous)
		: QString();
	const auto budget = std::max(
		1000,
		maxChars
			- int(rules.size())
			- int(format.size())
			- int(trimmed.size())
			- int(previous.size())
			- 1000);
	const auto chat = Transcript(lines, me, budget);
	auto result = QStringLiteral("You are my relationship advisor for the "
		"chat below. \"")
		+ me
		+ QStringLiteral("\" is me; every other name is another person. ")
		+ ((chat.others > 1)
			? QStringLiteral("This is a group chat with several people. ")
			: QString())
		+ QStringLiteral("Help me understand where things stand and what "
			"to write next. The other person may be a friend, a colleague, "
			"a relative, a partner or a date: judge from the messages and "
			"my note, and say so when it is unclear.\n\n")
		+ rules
		+ QChar('\n')
		+ format
		+ QStringLiteral("\nChat (oldest first):\n")
		+ (chat.transcript.isEmpty()
			? QStringLiteral("(none)")
			: chat.transcript);
	if (!previous.isEmpty()) {
		result += QStringLiteral("\n\nYour note from last time (it may be "
			"out of date; the messages win): ")
			+ previous;
	}
	if (!trimmed.isEmpty()) {
		result += QStringLiteral("\n\nMy note: ") + trimmed;
	} else {
		result += QStringLiteral("\n\nI gave no note; tell me how you read "
			"this chat and what I could send.");
	}
	return result;
}

Advice Parse(const QString &text) {
	auto result = Advice();
	if (text.trimmed().isEmpty()) {
		return result;
	}
	const auto lines = text.split(QChar('\n'));
	const auto complete = text.endsWith(QChar('\n'));
	auto section = Section::Read;
	for (auto i = 0, count = int(lines.size()); i != count; ++i) {
		const auto last = (i + 1 == count) && !complete;
		const auto raw = lines[i].trimmed();
		auto rest = QString();
		const auto tag = TagOf(raw, rest);
		if (tag != Section::None) {
			section = tag;
			if (section == Section::Reply) {
				if (result.replies.size() < kCandidates) {
					result.replies.push_back(Unquote(rest));
				} else {
					section = Section::None;
				}
				continue;
			}
		} else if (raw.isEmpty() || (last && MayBecomeTag(raw))) {
			continue;
		} else {
			rest = raw;
		}
		switch (section) {
		case Section::Alert: Append(result.alert, rest); break;
		case Section::Read: Append(result.read, rest); break;
		case Section::Next: Append(result.next, rest); break;
		case Section::Memo: Append(result.memo, rest); break;
		case Section::Reply:
			Append(result.replies.back(), Unquote(rest));
			break;
		case Section::None: break;
		}
	}
	result.replies.removeAll(QString());
	result.memo = CleanMemo(result.memo);
	return result;
}

QString Describe(const Advice &advice) {
	return QStringLiteral("alert=[")
		+ advice.alert
		+ QStringLiteral("] read=[")
		+ advice.read
		+ QStringLiteral("] replies=[")
		+ advice.replies.join(QStringLiteral(" | "))
		+ QStringLiteral("] next=[")
		+ advice.next
		+ QStringLiteral("] memo=[")
		+ advice.memo
		+ QChar(']');
}

QString CleanMemo(const QString &text) {
	return Flatten(text, kMaxMemoChars);
}

QString FindMemo(const std::vector<Memo> &memos, qint64 peerId) {
	for (const auto &memo : memos) {
		if (memo.peerId == peerId) {
			return memo.text;
		}
	}
	return QString();
}

void PutMemo(std::vector<Memo> &memos, Memo memo) {
	memo.text = CleanMemo(memo.text);
	memos.erase(
		std::remove_if(memos.begin(), memos.end(), [&](const Memo &m) {
			return m.peerId == memo.peerId;
		}),
		memos.end());
	if (memo.text.isEmpty() || !memo.peerId) {
		return;
	}
	memos.push_back(std::move(memo));
	std::stable_sort(memos.begin(), memos.end(), [](
			const Memo &a,
			const Memo &b) {
		return a.date > b.date;
	});
	if (int(memos.size()) > kMaxMemos) {
		memos.resize(kMaxMemos);
	}
}

QByteArray SerializeMemos(const std::vector<Memo> &memos) {
	auto list = QJsonArray();
	for (const auto &memo : memos) {
		auto object = QJsonObject();
		object.insert(
			QStringLiteral("peer"),
			QString::number(memo.peerId));
		object.insert(QStringLiteral("text"), memo.text);
		object.insert(QStringLiteral("date"), double(memo.date));
		list.push_back(object);
	}
	auto root = QJsonObject();
	root.insert(QStringLiteral("version"), 1);
	root.insert(QStringLiteral("memos"), list);
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::vector<Memo> ParseMemos(const QByteArray &data) {
	auto result = std::vector<Memo>();
	const auto root = QJsonDocument::fromJson(data).object();
	const auto list = root.value(QStringLiteral("memos")).toArray();
	for (const auto &value : list) {
		const auto object = value.toObject();
		auto memo = Memo();
		memo.peerId = object.value(
			QStringLiteral("peer")).toString().toLongLong();
		memo.text = object.value(QStringLiteral("text")).toString();
		memo.date = qint64(object.value(QStringLiteral("date")).toDouble());
		PutMemo(result, std::move(memo));
	}
	return result;
}

} // namespace Luckgram::AI::Advisor
