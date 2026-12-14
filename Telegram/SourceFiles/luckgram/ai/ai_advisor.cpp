/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/ai/ai_advisor.h"

#include "chat_helpers/compose/compose_show.h"
#include "core/application.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "luckgram/ai/ai_advisor_logic.h"
#include "luckgram/ai/ai_compose_logic.h"
#include "luckgram/ai/ai_writing_registry.h"
#include "luckgram/luckgram_ai.h"
#include "luckgram/luckgram_api.h"
#include "luckgram/luckgram_features.h"
#include "luckgram/luckgram_settings.h"
#include "luckgram/luckgram_storage.h"
#include "luckgram/luckgram_strings.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>

namespace Luckgram::AI {
namespace {

[[nodiscard]] bool AdvisorEnabled() {
	return Settings::IsEnabled(QString::fromLatin1(Features::kAiAdvisor));
}

[[nodiscard]] bool MemoryEnabled() {
	return Settings::IsEnabled(
		QString::fromLatin1(Features::kAiAdvisorMemory));
}

[[nodiscard]] QString MemosName() {
	return u"ai_advisor_memos"_q;
}

[[nodiscard]] std::vector<Advisor::Memo> LoadMemos(
		not_null<Main::Session*> session) {
	return Advisor::ParseMemos(Storage::ReadAccount(session, MemosName()));
}

[[nodiscard]] qint64 ChatId(not_null<WritingHost*> host) {
	const auto history = host->history();
	return history ? qint64(history->peer->id.value) : 0;
}

[[nodiscard]] QString LoadMemo(
		not_null<WritingHost*> host,
		qint64 peerId) {
	return (peerId && MemoryEnabled())
		? Advisor::FindMemo(LoadMemos(host->session()), peerId)
		: QString();
}

void SaveMemo(
		not_null<WritingHost*> host,
		qint64 peerId,
		const QString &text) {
	if (!peerId) {
		return;
	}
	const auto session = host->session();
	auto memos = LoadMemos(session);
	Advisor::PutMemo(memos, {
		.peerId = peerId,
		.text = text,
		.date = QDateTime::currentSecsSinceEpoch(),
	});
	Storage::WriteAccount(
		session,
		MemosName(),
		Advisor::SerializeMemos(memos));
}

[[nodiscard]] bool AdvisorFits(not_null<WritingHost*> host) {
	const auto history = host->history();
	if (!history) {
		return false;
	}
	const auto peer = history->peer;
	return !peer->isSelf()
		&& !peer->isBot()
		&& !peer->isServiceUser()
		&& !peer->isBroadcast();
}

[[nodiscard]] QString Me() {
	return Tr("我", "Me");
}

[[nodiscard]] QString ItemText(not_null<HistoryItem*> item) {
	const auto text = item->originalText().text;
	if (!text.isEmpty()) {
		return text;
	}
	const auto media = item->media();
	if (!media) {
		return QString();
	} else if (media->photo()) {
		return Tr("[图片]", "[Photo]");
	} else if (const auto document = media->document()) {
		if (document->isVoiceMessage()) {
			return Tr("[语音]", "[Voice message]");
		} else if (document->isVideoFile() || document->isVideoMessage()) {
			return Tr("[视频]", "[Video]");
		} else if (document->sticker()) {
			return Tr("[贴纸]", "[Sticker]");
		}
		return Tr("[文件]", "[File]");
	}
	return QString();
}

[[nodiscard]] std::vector<Advisor::Line> Lines(
		not_null<History*> history,
		MsgId topicRootId) {
	auto result = std::vector<Advisor::Line>();
	const auto full = [&] {
		return int(result.size()) >= Advisor::kContextMessages;
	};
	for (auto b = history->blocks.rbegin(); b != history->blocks.rend(); ++b) {
		const auto &messages = (*b)->messages;
		for (auto m = messages.rbegin(); m != messages.rend(); ++m) {
			if (full()) {
				break;
			}
			const auto item = (*m)->data();
			if (item->isService() || !item->isRegular()) {
				continue;
			} else if (topicRootId
				&& item->id != topicRootId
				&& item->topicRootId() != topicRootId
				&& item->replyToTop() != topicRootId) {
				continue;
			}
			const auto text = ItemText(item);
			if (text.isEmpty()) {
				continue;
			}
			const auto from = item->from();
			result.push_back({
				.senderId = qint64(from->id.value),
				.out = item->out(),
				.name = from->name(),
				.time = QDateTime::fromSecsSinceEpoch(
					item->date()).toString(u"MM-dd HH:mm"_q),
				.text = text,
			});
		}
		if (full()) {
			break;
		}
	}
	ranges::reverse(result);
	return result;
}

struct PanelState {
	Api::RequestPtr request;
	TextWithTags note;
	qint64 peerId = 0;
	Ui::RpWidget *panel = nullptr;
	Ui::FlatLabel *status = nullptr;
	Ui::FlatLabel *alert = nullptr;
	Ui::FlatLabel *read = nullptr;
	Ui::VerticalLayout *list = nullptr;
	Ui::FlatLabel *next = nullptr;
	Ui::FlatLabel *memo = nullptr;
	Ui::LinkButton *forget = nullptr;
	std::vector<Ui::AbstractButton*> rows;
	std::vector<Ui::FlatLabel*> labels;
	std::vector<QString> texts;
	Ui::LinkButton *again = nullptr;
	Ui::LinkButton *undo = nullptr;
	bool picked = false;
};

void SetBlock(not_null<Ui::FlatLabel*> label, const QString &text) {
	label->setText(text);
	label->setVisible(!text.isEmpty());
}

void ShowMemo(not_null<PanelState*> state, const QString &memo) {
	SetBlock(
		state->memo,
		memo.isEmpty() ? QString() : (Tr("已记住：", "Remembered: ") + memo));
	state->forget->setVisible(!memo.isEmpty());
}

void ShowReplies(
		not_null<WritingHost*> host,
		not_null<PanelState*> state,
		const QStringList &replies) {
	const auto padding = st::historySendPadding;
	for (auto i = 0, count = int(replies.size()); i != count; ++i) {
		if (i >= int(state->rows.size())) {
			const auto row = state->list->add(
				object_ptr<Ui::AbstractButton>(state->list));
			const auto label = Ui::CreateChild<Ui::FlatLabel>(
				row,
				QString(),
				st::luckgramAiTextLabel);
			label->setAttribute(Qt::WA_TransparentForMouseEvents);
			row->widthValue() | rpl::on_next([=](int width) {
				label->resizeToWidth(std::max(0, width - 4 * padding));
				row->resize(width, label->height() + 2 * padding);
				label->moveToLeft(2 * padding, padding, width);
			}, row->lifetime());
			label->heightValue() | rpl::skip(1) | rpl::on_next([=] {
				const auto width = row->width();
				row->resize(width, label->height() + 2 * padding);
			}, row->lifetime());
			row->paintRequest() | rpl::on_next([=](QRect clip) {
				if (row->isOver()) {
					QPainter(row).fillRect(clip, st::windowBgOver);
				}
			}, row->lifetime());
			const auto index = int(state->rows.size());
			row->setClickedCallback([=] {
				if (ChatId(host) != state->peerId) {
					return;
				}
				const auto &text = state->texts[index];
				host->setText({ text }, !state->picked);
				state->picked = true;
				state->undo->show();
			});
			state->rows.push_back(row);
			state->labels.push_back(label);
			state->texts.emplace_back();
		}
		state->texts[i] = replies[i];
		state->labels[i]->setText(replies[i]);
	}
}

void ShowAdvice(
		not_null<WritingHost*> host,
		not_null<PanelState*> state,
		const Advisor::Advice &advice) {
	if (!advice.alert.isEmpty() || !advice.read.isEmpty()) {
		state->status->hide();
	}
	SetBlock(state->alert, advice.alert);
	SetBlock(state->read, advice.read);
	ShowReplies(host, state, advice.replies);
	SetBlock(state->next, advice.next);
}

void Generate(not_null<WritingHost*> host, not_null<PanelState*> state) {
	if (const auto request = base::take(state->request)) {
		request->cancel();
	}
	const auto history = host->history();
	if (!history || ChatId(host) != state->peerId) {
		host->hidePanel(state->panel);
		return;
	}
	const auto peerId = state->peerId;
	for (const auto row : state->rows) {
		delete row; // VerticalLayout removes the row.
	}
	state->rows.clear();
	state->labels.clear();
	state->texts.clear();
	state->alert->hide();
	state->read->hide();
	state->next->hide();
	state->memo->hide();
	state->status->setText(Tr("正在看这段聊天…", "Reading the chat…"));
	state->status->show();
	state->again->setEnabled(false);

	const auto limit = int(Settings::RemoteNumber(
		u"ai.max_input_chars"_q,
		kDefaultMaxInputChars));
	const auto memory = Advisor::Memory{
		.on = MemoryEnabled(),
		.previous = LoadMemo(host, peerId),
	};
	ShowMemo(state, memory.previous);
	auto args = ChatArgs();
	args.task = QString::fromLatin1(kTaskChat);
	args.stream = true;
	args.messages.push_back({
		u"user"_q,
		Advisor::Request(
			Lines(history, host->topicRootId()),
			state->note.text,
			Me(),
			limit,
			memory),
	});
	const auto list = state->list;
	state->request = Chat(
		std::move(args),
		crl::guard(list, [=](QString, QString soFar) {
			ShowAdvice(host, state, Advisor::Parse(soFar));
		}),
		crl::guard(list, [=](QString text) {
			state->request = nullptr;
			state->again->setEnabled(true);
			const auto advice = Advisor::Parse(text + QChar('\n'));
			ShowAdvice(host, state, advice);
			if (advice == Advisor::Advice()) {
				state->status->setText(Tr(
					"没有得到建议，请再试一次",
					"No advice. Please try again"));
				state->status->show();
			} else {
				state->status->hide();
			}
			if (memory.on && !advice.memo.isEmpty()) {
				SaveMemo(host, peerId, advice.memo);
				ShowMemo(state, LoadMemo(host, peerId));
			}
		}),
		crl::guard(list, [=](Api::Error error) {
			state->request = nullptr;
			state->again->setEnabled(true);
			state->status->setText(Api::ErrorText(error.code));
			state->status->show();
		}));
}

void ShowPanel(not_null<WritingHost*> host) {
	auto panel = object_ptr<Ui::VerticalLayout>((QWidget*)nullptr);
	const auto raw = panel.data();
	const auto state = raw->lifetime().make_state<PanelState>();
	state->note = host->text();
	state->peerId = ChatId(host);
	state->panel = raw;
	raw->lifetime().add([=] {
		if (const auto request = base::take(state->request)) {
			request->cancel();
		}
	});
	raw->paintRequest() | rpl::on_next([=](QRect clip) {
		auto p = QPainter(raw);
		p.fillRect(clip, st::historyComposeAreaBg);
		p.fillRect(0, 0, raw->width(), st::lineWidth, st::shadowFg);
	}, raw->lifetime());

	const auto padding = st::historySendPadding;
	const auto header = raw->add(object_ptr<Ui::RpWidget>(raw));
	header->resize(header->width(), st::historyReplyHeight * 3 / 4);
	const auto title = Ui::CreateChild<Ui::FlatLabel>(
		header,
		Tr("关系军师", "Relationship advisor"),
		st::defaultSubTextLabel);
	state->undo = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("撤销", "Undo"));
	state->undo->hide();
	state->forget = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("忘记", "Forget"));
	state->forget->hide();
	state->again = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("再看一次", "Try again"));
	const auto close = Ui::CreateChild<Ui::LinkButton>(header, u"✕"_q);
	header->widthValue() | rpl::on_next([=](int width) {
		const auto top = [&](not_null<QWidget*> w) {
			return (header->height() - w->height()) / 2;
		};
		auto right = 2 * padding;
		close->moveToRight(right, top(close), width);
		right += close->width() + 2 * padding;
		state->again->moveToRight(right, top(state->again), width);
		right += state->again->width() + 2 * padding;
		state->undo->moveToRight(right, top(state->undo), width);
		right += state->undo->width() + 2 * padding;
		state->forget->moveToRight(right, top(state->forget), width);
		title->moveToLeft(2 * padding, top(title), width);
	}, header->lifetime());

	const auto margins = QMargins(2 * padding, 0, 2 * padding, padding);
	state->status = raw->add(
		object_ptr<Ui::FlatLabel>(raw, QString(), st::luckgramAiTextLabel),
		margins);
	state->alert = raw->add(
		object_ptr<Ui::FlatLabel>(raw, QString(), st::luckgramAiTextLabel),
		margins);
	state->alert->setTextColorOverride(st::attentionButtonFg->c);
	state->read = raw->add(
		object_ptr<Ui::FlatLabel>(raw, QString(), st::luckgramAiTextLabel),
		margins);
	state->list = raw->add(object_ptr<Ui::VerticalLayout>(raw));
	state->next = raw->add(
		object_ptr<Ui::FlatLabel>(
			raw,
			QString(),
			st::luckgramAiSubTextLabel),
		QMargins(2 * padding, padding, 2 * padding, 0));
	state->memo = raw->add(
		object_ptr<Ui::FlatLabel>(
			raw,
			QString(),
			st::luckgramAiSubTextLabel),
		QMargins(2 * padding, padding, 2 * padding, 0));
	raw->add(
		object_ptr<Ui::FlatLabel>(
			raw,
			Tr(
				"AI 生成，可能有误。点一条建议会填进输入框，不会自动发送。"
				"先在输入框写下你的想法再打开，建议会更贴合。",
				"AI generated, may be wrong. Clicking a suggestion fills "
				"the field and never sends. Type what you want first for "
				"closer advice."),
			st::luckgramAiSubTextLabel),
		QMargins(2 * padding, padding, 2 * padding, padding));

	state->undo->setClickedCallback([=] {
		if (ChatId(host) != state->peerId) {
			return;
		}
		host->undo();
		state->picked = false;
		state->undo->hide();
	});
	state->forget->setClickedCallback([=] {
		SaveMemo(host, state->peerId, QString());
		ShowMemo(state, QString());
	});
	state->again->setClickedCallback([=] {
		Generate(host, state);
	});
	close->setClickedCallback([=] {
		host->hidePanel(raw);
	});

	host->showPanel(std::move(panel));
	Generate(host, state);
}

} // namespace

void AdvisorMemoryToggled(bool enabled) {
	if (enabled
		|| !Core::IsAppLaunched()
		|| !Core::App().domain().started()) {
		return;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		Storage::RemoveAccount(account.get(), MemosName());
	}
}

void RegisterAdvisorItem() {
	RegisterWritingItem({
		.id = u"ai_advisor"_q,
		.titleZh = "关系军师",
		.titleEn = "Relationship advisor",
		.icon = &st::menuIconProfile,
		.order = Advisor::kMenuOrder,
		.allowEmptyText = true,
		.visible = [](not_null<WritingHost*> host) {
			return AdvisorEnabled() && AdvisorFits(host);
		},
		.action = [](not_null<WritingHost*> host) {
			WithConsent(host->show(), crl::guard(host.get(), [=] {
				ShowPanel(host);
			}));
		},
	});
}

} // namespace Luckgram::AI
