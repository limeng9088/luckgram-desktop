/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace Luckgram::AI {

void RegisterAdvisorItem();
void AdvisorMemoryToggled(bool enabled);

// The advisor is (being) shown as this window's third column: the layout
// keeps three columns for it, like for the info column.
[[nodiscard]] bool AdvisorColumnWanted(
	const Window::SessionController *controller);

} // namespace Luckgram::AI
