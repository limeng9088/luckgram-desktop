/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include "luckgram/luckgram_compose_slots.h"

namespace Main {
class Session;
} // namespace Main

// Spec 34: 「CiCy」 in the 「+」 menu opens the CiCy web app (the web build of
// cicy-mobile) in a webview panel: sign in to CiCy, see your computers, chat
// with their agents. Nothing from Telegram is passed to the page; it keeps
// its own sign-in in the webview's storage. Same key and address as mobile
// (LuckgramCicy).
namespace Luckgram::Cicy {

inline constexpr auto kFeature = "cicy";
inline constexpr auto kUrl = "https://m.cicy-ai.com/";

[[nodiscard]] bool Enabled();

// Opens the panel, or brings the open one to the front.
void Open(not_null<Main::Session*> session);

[[nodiscard]] Compose::Slot CreateSlot(const Compose::SlotContext &context);

} // namespace Luckgram::Cicy
