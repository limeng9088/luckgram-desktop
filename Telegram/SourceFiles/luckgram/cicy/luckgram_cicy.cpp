/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/cicy/luckgram_cicy.h"

#include "base/weak_ptr.h"
#include "chat_helpers/compose/compose_show.h"
#include "core/ui_integration.h" // TextContext
#include "luckgram/luckgram_settings.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/chat/attach/attach_bot_downloads.h"
#include "ui/chat/attach/attach_bot_webview.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/dropdown_menu.h"
#include "window/themes/window_theme.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_menu_icons.h"

namespace Luckgram::Cicy {
namespace {

// The panel is Telegram's mini app window showing a plain page: everything a
// mini app could ask of the account is refused.
class Instance final
	: public base::has_weak_ptr
	, public Ui::BotWebView::Delegate {
public:
	explicit Instance(not_null<Main::Session*> session);

	[[nodiscard]] not_null<Main::Session*> session() const {
		return _session;
	}
	void activate();

	Webview::ThemeParams botThemeParams() override;
	Ui::Text::MarkedContext botTextContext() override;
	auto botDownloads(bool forceCheck = false)
		-> const std::vector<Ui::BotWebView::DownloadsEntry> & override;
	void botDownloadsAction(
		uint32 id,
		Ui::BotWebView::DownloadsAction type) override;
	bool botHandleLocalUri(QString uri, bool keepOpen) override;
	void botHandleInvoice(QString slug) override;
	void botHandleMenuButton(Ui::BotWebView::MenuButton button) override;
	bool botValidateExternalLink(QString uri) override;
	void botOpenIvLink(QString uri) override;
	void botSendData(QByteArray data) override;
	void botSwitchInlineQuery(
		std::vector<QString> chatTypes,
		QString query) override;
	void botCheckWriteAccess(Fn<void(bool allowed)> callback) override;
	void botAllowWriteAccess(Fn<void(bool allowed)> callback) override;
	bool botStorageWrite(
		QString key,
		std::optional<QString> value) override;
	std::optional<QString> botStorageRead(QString key) override;
	void botStorageClear() override;
	void botRequestEmojiStatusAccess(
		Fn<void(bool allowed)> callback) override;
	void botSharePhone(Fn<void(bool shared)> callback) override;
	void botInvokeCustomMethod(
		Ui::BotWebView::CustomMethodRequest request) override;
	void botSetEmojiStatus(
		Ui::BotWebView::SetEmojiStatusRequest request) override;
	void botDownloadFile(
		Ui::BotWebView::DownloadFileRequest request) override;
	void botResolveButtonEmoji(
		Ui::BotWebView::ResolveButtonEmojiRequest request) override;
	void botSendPreparedMessage(
		Ui::BotWebView::SendPreparedMessageRequest request) override;
	void botRequestChat(
		Ui::BotWebView::RequestChatRequest request) override;
	void botVerifyAge(int age) override;
	void botOpenTermsOfService() override;
	void botOpenPrivacyPolicy() override;
	void botClose() override;

private:
	const not_null<Main::Session*> _session;
	const std::vector<Ui::BotWebView::DownloadsEntry> _downloads;
	std::unique_ptr<Ui::BotWebView::Panel> _panel;

};

[[nodiscard]] std::unique_ptr<Instance> &Current() {
	static auto result = std::unique_ptr<Instance>();
	return result;
}

Instance::Instance(not_null<Main::Session*> session)
: _session(session) {
	// The page's sign-in lives in this account's "other" webview storage,
	// apart from the mini apps' one.
	_panel = Ui::BotWebView::Show({
		.url = QString::fromLatin1(kUrl),
		.storageId = _session->local().resolveStorageIdOther(),
		.title = rpl::single(u"CiCy"_q),
		.bottom = rpl::single(u"m.cicy-ai.com"_q),
		.delegate = static_cast<Ui::BotWebView::Delegate*>(this),
		.menuButtons = Ui::BotWebView::MenuButton::None,
	});
	_session->lifetime().add([=] {
		if (Current() && Current()->session() == session) {
			Current() = nullptr;
		}
	});
}

void Instance::activate() {
	if (_panel) {
		_panel->requestActivate();
	}
}

Webview::ThemeParams Instance::botThemeParams() {
	return Window::Theme::WebViewParams();
}

Ui::Text::MarkedContext Instance::botTextContext() {
	return Core::TextContext({ .session = _session });
}

auto Instance::botDownloads(bool forceCheck)
-> const std::vector<Ui::BotWebView::DownloadsEntry> & {
	return _downloads;
}

void Instance::botDownloadsAction(
		uint32 id,
		Ui::BotWebView::DownloadsAction type) {
}

bool Instance::botHandleLocalUri(QString uri, bool keepOpen) {
	// Every address is the page's own business: nothing opens in Luckgram.
	return false;
}

void Instance::botHandleInvoice(QString slug) {
}

void Instance::botHandleMenuButton(Ui::BotWebView::MenuButton button) {
}

bool Instance::botValidateExternalLink(QString uri) {
	const auto lower = uri.toLower();
	return lower.startsWith(u"https://"_q) || lower.startsWith(u"http://"_q);
}

void Instance::botOpenIvLink(QString uri) {
}

void Instance::botSendData(QByteArray data) {
}

void Instance::botSwitchInlineQuery(
		std::vector<QString> chatTypes,
		QString query) {
}

void Instance::botCheckWriteAccess(Fn<void(bool allowed)> callback) {
	callback(false);
}

void Instance::botAllowWriteAccess(Fn<void(bool allowed)> callback) {
	callback(false);
}

bool Instance::botStorageWrite(
		QString key,
		std::optional<QString> value) {
	return false;
}

std::optional<QString> Instance::botStorageRead(QString key) {
	return std::nullopt;
}

void Instance::botStorageClear() {
}

void Instance::botRequestEmojiStatusAccess(
		Fn<void(bool allowed)> callback) {
	callback(false);
}

void Instance::botSharePhone(Fn<void(bool shared)> callback) {
	callback(false);
}

void Instance::botInvokeCustomMethod(
		Ui::BotWebView::CustomMethodRequest request) {
	request.callback(base::make_unexpected(u"UNSUPPORTED"_q));
}

void Instance::botSetEmojiStatus(
		Ui::BotWebView::SetEmojiStatusRequest request) {
	request.callback(u"UNSUPPORTED"_q);
}

void Instance::botDownloadFile(
		Ui::BotWebView::DownloadFileRequest request) {
	request.callback(false);
}

void Instance::botResolveButtonEmoji(
		Ui::BotWebView::ResolveButtonEmojiRequest request) {
	request.callback(QImage());
}

void Instance::botSendPreparedMessage(
		Ui::BotWebView::SendPreparedMessageRequest request) {
	request.callback(u"UNSUPPORTED"_q);
}

void Instance::botRequestChat(
		Ui::BotWebView::RequestChatRequest request) {
	request.callback(u"UNSUPPORTED"_q);
}

void Instance::botVerifyAge(int age) {
}

void Instance::botOpenTermsOfService() {
}

void Instance::botOpenPrivacyPolicy() {
}

void Instance::botClose() {
	// Called from inside the panel: it can't be destroyed right here.
	crl::on_main(this, [=] {
		if (Current().get() == this) {
			Current() = nullptr;
		}
	});
}

} // namespace

bool Enabled() {
	return Settings::IsEnabled(QString::fromLatin1(kFeature));
}

void Open(not_null<Main::Session*> session) {
	auto &current = Current();
	if (current && current->session() == session) {
		current->activate();
		return;
	}
	current = nullptr;
	current = std::make_unique<Instance>(session);
}

Compose::Slot CreateSlot(const Compose::SlotContext &context) {
	auto button = object_ptr<Ui::IconButton>(
		context.parent,
		st::historyLuckgramCicy);
	const auto show = context.show;
	const auto open = [=] {
		if (show && Enabled()) {
			Open(&show->session());
		}
	};
	button->setClickedCallback(open);
	return {
		.widget = std::move(button),
		.wanted = Settings::EnabledValue(QString::fromLatin1(kFeature)),
		// Last of the Luckgram items in the 「+」 menu, as on mobile.
		.plus = [=](not_null<Ui::DropdownMenu*> menu) {
			if (Enabled()) {
				menu->addAction(u"CiCy"_q, open, &st::menuIconBot);
			}
		},
	};
}

} // namespace Luckgram::Cicy
