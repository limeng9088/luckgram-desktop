/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include "settings/settings_type.h"

namespace Window {
class SessionController;
} // namespace Window

// D2 (mobile 00): the one registry of Luckgram switches. The settings page
// ("Luckgram 功能") is generated from it: adding an entry here is all it
// takes for a new switch to appear. Keys are the same as mobile
// (features.<key> in GET /v1/config); features the desktop app doesn't have
// yet are not listed.
namespace Luckgram::Features {

// Same groups and order as mobile (LuckgramFeature.Group).
enum class Group {
	AccountPrivacy,
	MessagesLanguage,
	MediaCallsStorage,
	ProfileOrganize,
	Discover, // D10: People Nearby, Square (mobile LuckgramFeature.Group.DISCOVER).
	AI,
	Debug, // Only in dev builds.
};

struct Feature {
	QString key;
	Group group = Group::Debug;
	const char *titleZh = "";
	const char *titleEn = "";
	const char *aboutZh = "";
	const char *aboutEn = "";
	bool defaultValue = false;
	// Own settings page ("有二级设置的点进去是自己的设置页"), or nullptr.
	Fn<::Settings::Type()> subpage;

	// Same hooks as mobile LuckgramFeature (D8, agreed with D2):
	// asked before the switch goes on / off; done(false) springs the switch
	// back, done(true) applies it.
	Fn<void(
		not_null<Window::SessionController*> controller,
		Fn<void(bool)> done)> confirmEnable;
	Fn<void(
		not_null<Window::SessionController*> controller,
		Fn<void(bool)> done)> confirmDisable;
	// The row disappears while this is true (the producer is re-read live).
	Fn<rpl::producer<bool>()> hiddenWhen;
	// After the user's switch changed.
	Fn<void(bool enabled)> onToggled;
};

[[nodiscard]] const std::vector<Feature> &All();
[[nodiscard]] const Feature *Find(const QString &key);
[[nodiscard]] std::vector<Group> Groups(); // In display order.
[[nodiscard]] QString GroupTitle(Group group);

// Debug build (or -D LUCKGRAM_DEV=ON): api-dev, debug switches and page.
[[nodiscard]] bool IsDevBuild();

inline constexpr auto kDebugDemo = "debug_demo";

// D7 AI (same keys as mobile, features.<key> in GET /v1/config).
inline constexpr auto kAiAssistant = "ai_assistant"; // 18
inline constexpr auto kAiAssistantRow = "ai_assistant_row"; // 18 需求 1
inline constexpr auto kAiImage = "ai_image"; // 23
inline constexpr auto kAiAgents = "ai_agents"; // 22
inline constexpr auto kAiAgentMarket = "ai_agent_market"; // 30
inline constexpr auto kAiWriting = "ai_writing"; // 21
inline constexpr auto kAiPost = "ai_post"; // 24
inline constexpr auto kAiReply = "ai_reply"; // 20
inline constexpr auto kAiAdvisor = "ai_advisor";
inline constexpr auto kAiAdvisorMemory = "ai_advisor_memory";
inline constexpr auto kAiSummary = "ai_summary"; // 19

} // namespace Luckgram::Features
