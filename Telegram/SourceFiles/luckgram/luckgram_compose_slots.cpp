/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/luckgram_compose_slots.h"

#include "base/unique_qptr.h"
#include "luckgram/ai/ai_writing.h"
#include "luckgram/cicy/luckgram_cicy.h"
#include "luckgram/quickreplies/quick_replies.h"
#include "luckgram/transcribe/luckgram_dictation.h"
#include "luckgram/translate/translate_out.h"
#include "ui/rp_widget.h"
#include "luckgram/luckgram_settings.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/dropdown_menu.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_menu_icons.h"

namespace Luckgram::Compose {
namespace {

using Create = Slot(*)(const SlotContext &context);

struct Factory {
	Create create = nullptr;
	int plusOrder = 0; // Position in the 「+」 menu, mobile order.
};

// In the bar nearest to the send button first: [... ✦][send]. The 「+」
// menu follows mobile specs#94: quick replies, voice input, AI writing,
// translate.
[[nodiscard]] std::vector<Factory> Factories() {
	return {
		{ Luckgram::AI::CreateWritingSlot, 3 }, // D7: ✦ AI.
		{ Luckgram::Translate::CreateSendSlot, 4 }, // D6: translation.
		{ Luckgram::Transcribe::CreateDictationSlot, 2 }, // D6: voice.
		{ Luckgram::QuickReplies::CreateSlot, 1 }, // D6: quick replies.
		{ Luckgram::Cicy::CreateSlot, 5 }, // Spec 34: CiCy.
	};
}

} // namespace

struct RightSlots::Entry {
	base::unique_qptr<Ui::RpWidget> widget;
	Fn<void(not_null<Ui::DropdownMenu*>)> plus;
	int plusOrder = 0;
	bool shown = false;
};

bool CompactEnabled() {
	return Settings::IsEnabled(QString::fromLatin1(kCompactFeature));
}

rpl::producer<bool> CompactValue() {
	return Settings::EnabledValue(QString::fromLatin1(kCompactFeature));
}

void SetupPlusIcon(not_null<Ui::IconButton*> attach) {
	if (attach->property("luckgramPlus").toBool()) {
		return; // Once per button.
	}
	attach->setProperty("luckgramPlus", true);
	CompactValue() | rpl::on_next([=](bool compact) {
		if (compact) {
			attach->setIconOverride(
				&st::historyLuckgramPlusIcon,
				&st::historyLuckgramPlusIconOver);
		} else {
			attach->setIconOverride(nullptr, nullptr);
		}
	}, attach->lifetime());
}

void RightSlots::setPlusMenu(bool exists) {
	_plusMenu = exists;
}

void RightSlots::fillPlusMenu(not_null<Ui::DropdownMenu*> menu) {
	setPlusMenu(CompactEnabled());
	if (!CompactEnabled()) {
		return;
	}
	auto sorted = std::vector<not_null<Entry*>>();
	for (const auto &entry : _entries) {
		sorted.push_back(entry.get());
	}
	ranges::stable_sort(sorted, std::less<>(), [](not_null<Entry*> e) {
		return e->plusOrder;
	});
	auto separated = false;
	for (const auto entry : sorted) {
		if (!entry->plus) {
			continue;
		} else if (!separated && !menu->actions().empty()) {
			menu->addSeparator();
			separated = true;
		}
		entry->plus(menu);
	}
}

struct SendMenuItems {
	uint64 id = 0;
	Fn<void(not_null<Ui::PopupMenu*>)> fill;
};

[[nodiscard]] std::map<QWidget*, std::vector<SendMenuItems>> &SendMenus() {
	static const auto result
		= new std::map<QWidget*, std::vector<SendMenuItems>>();
	return *result;
}

void AddSendMenuItems(
		not_null<QWidget*> send,
		Fn<void(not_null<Ui::PopupMenu*>)> fill,
		rpl::lifetime &lifetime) {
	static auto lastId = uint64();
	const auto id = ++lastId;
	const auto key = send.get();
	SendMenus()[key].push_back({ .id = id, .fill = std::move(fill) });
	lifetime.add([=] {
		auto &menus = SendMenus();
		const auto i = menus.find(key);
		if (i == end(menus)) {
			return;
		}
		auto &list = i->second;
		list.erase(
			ranges::remove(list, id, &SendMenuItems::id),
			end(list));
		if (list.empty()) {
			menus.erase(i);
		}
	});
}

void FillSendMenu(QWidget *send, not_null<Ui::PopupMenu*> menu) {
	const auto i = SendMenus().find(send);
	if (i == end(SendMenus())) {
		return;
	}
	const auto copy = i->second; // A fill may add or remove items.
	for (const auto &items : copy) {
		items.fill(menu);
	}
}

RightSlots::RightSlots(
		SlotContext context,
		not_null<Ui::RpWidget*> send,
		Fn<void()> relayout) {
	context.send = send;
	// The owner lays out right after construction, no callback needed yet.
	const auto constructing = std::make_shared<bool>(true);
	for (const auto &factory : Factories()) {
		auto slot = factory.create(context);
		if (!slot.widget) {
			continue;
		}
		const auto widget = slot.widget.release();
		widget->setParent(context.parent);
		widget->hide();
		auto entry = std::make_unique<Entry>();
		entry->widget.reset(widget);
		entry->plus = std::move(slot.plus);
		entry->plusOrder = factory.plusOrder;
		const auto raw = entry.get();
		_entries.push_back(std::move(entry));

		rpl::combine(
			std::move(slot.wanted),
			send->shownValue(),
			CompactValue(),
			_plusMenu.value()
		) | rpl::map([hasPlus = bool(raw->plus)](
				bool wanted,
				bool sendShown,
				bool compact,
				bool plusMenu) {
			// specs#94: in the 「+」 menu instead while the bar is compact
			// and the chat has that menu.
			return wanted
				&& sendShown
				&& !(compact && hasPlus && plusMenu);
		}) | rpl::distinct_until_changed(
		) | rpl::on_next([=](bool shown) {
			raw->shown = shown;
			raw->widget->setVisible(shown);
			if (relayout && !*constructing) {
				relayout();
			}
		}, _lifetime);
	}
	*constructing = false;
}

RightSlots::~RightSlots() = default;

int RightSlots::width() const {
	auto result = 0;
	for (const auto &entry : _entries) {
		if (entry->shown) {
			result += entry->widget->width();
		}
	}
	return result;
}

int RightSlots::moveToRight(int right, int top) {
	for (const auto &entry : _entries) {
		if (entry->shown) {
			entry->widget->moveToRight(right, top);
			right += entry->widget->width();
		}
	}
	return right;
}

void RightSlots::raise() {
	for (const auto &entry : _entries) {
		entry->widget->raise();
	}
}

} // namespace Luckgram::Compose
