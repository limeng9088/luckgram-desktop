/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

// The goutoujunshi skill (MIT, see luckgram/ai/goutoujunshi/LICENSE) as it
// is published: its instructions and every reference file, word for word.
// The advisor works by them and writes no rules of its own. QtCore only.
namespace Luckgram::AI::Advisor::Skill {

// SKILL.md without its front matter.
[[nodiscard]] QString Instructions();

// The skill's copyright and permission notice, shown in the panel.
[[nodiscard]] QString License();

// "references/knowledge/….md", "references/practical/….md".
[[nodiscard]] QStringList Paths();

// Empty for a path that is not in Paths().
[[nodiscard]] QString Text(const QString &path);

} // namespace Luckgram::AI::Advisor::Skill
