/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#pragma once

#include "base/object_ptr.h"
#include "base/unique_qptr.h"

#include <QtCore/QPointer>

#include <rpl/producer.h>
#include <rpl/variable.h>

namespace Ui {
class RpWidget;
class InputField;
} // namespace Ui

// D7: the panel container above the message field (AI reply candidates,
// "已润色 · 撤销", AI post...), shared by HistoryWidget and ComposeControls.
// One panel at a time. It floats over the bottom of the message list, right
// above the compose area (and above the reply / forward preview), full
// width of that area; the panel decides its own height.
//
// A tall panel may ask for its own room instead (ReservePanelSpace): a host
// that can give it (HistoryWidget) shortens the message list by the panel's
// height, so the latest messages stay visible above the panel. Other hosts
// keep it floating.
//
// Hosts attach once with one line:
//   HistoryWidget:   AttachPanelHost(_field, _scroll, PanelAnchor::Bottom);
//   ComposeControls: AttachPanelHost(_field, _wrap.get(), PanelAnchor::Top);
// Features find it by the field (Compose::SlotContext::field).
//
// A panel sizes itself in resizeGetHeight (e.g. a Ui::VerticalLayout); it is
// destroyed when hidden or replaced (deleteLater, so a panel may close
// itself from its own button), or with the host.
namespace Luckgram::Compose {

enum class PanelAnchor {
	Bottom, // The panel's bottom is the anchor's bottom (the message list).
	Top, // The panel's bottom is the anchor's top (the compose area).
};

class PanelHost final {
public:
	PanelHost(not_null<QWidget*> anchor, PanelAnchor how);
	~PanelHost();

	[[nodiscard]] static PanelHost *For(not_null<Ui::InputField*> field);

	// Takes the panel, replacing (destroying) any other; returns it.
	Ui::RpWidget *show(object_ptr<Ui::RpWidget> panel);
	// Destroys the panel if it is the one shown.
	void hide(not_null<Ui::RpWidget*> panel);
	void hide();
	[[nodiscard]] Ui::RpWidget *current() const;

	// The height the shown panel asks the host to free below the anchor.
	void reserve(not_null<Ui::RpWidget*> panel);
	[[nodiscard]] int reservedHeight() const;
	[[nodiscard]] rpl::producer<int> reservedHeightValue() const;
	// How much of it the host really freed: the panel sits that much lower.
	void setApplied(int height);

private:
	void updateGeometry();
	void refreshReserved();

	const not_null<QWidget*> _anchor;
	const PanelAnchor _how;
	QPointer<QObject> _filter;
	base::unique_qptr<Ui::RpWidget> _panel;
	rpl::variable<int> _reserved = 0;
	int _applied = 0;
	bool _reserve = false;
	bool _updating = false;

};

// The shown panel gets its own room where the host can give it.
void ReservePanelSpace(not_null<Ui::RpWidget*> panel);

// Destroyed with the field.
void AttachPanelHost(
	not_null<Ui::InputField*> field,
	not_null<QWidget*> anchor,
	PanelAnchor how);

} // namespace Luckgram::Compose
