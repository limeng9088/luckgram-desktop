/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/ai/ai_advisor.h"

#include "api/api_transcribes.h"
#include "apiwrap.h"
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
#include "luckgram/luckgram_compose_panel.h"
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
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

#include <set>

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
			// What was said, when the voice message is already transcribed.
			const auto &entry = document->session().api().transcribes().entry(
				item);
			const auto heard = (!entry.failed && !entry.pending)
				? entry.result.trimmed()
				: QString();
			return heard.isEmpty()
				? Tr("[语音]", "[Voice message]")
				: (Tr("[语音] ", "[Voice message] ") + heard);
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

constexpr auto kMaxBodyHeight = 320;

struct PanelState {
	Api::RequestPtr request;
	TextWithTags note;
	qint64 peerId = 0;
	Ui::RpWidget *panel = nullptr;
	Ui::RpWidget *scrollWrap = nullptr;
	Ui::ScrollArea *scroll = nullptr;
	Ui::VerticalLayout *body = nullptr;
	std::vector<QPointer<Ui::RpWidget>> blocks;
	Ui::LinkButton *forget = nullptr;
	Ui::LinkButton *undo = nullptr;
	Ui::LinkButton *again = nullptr;
	Ui::LinkButton *rewrite = nullptr;
	Ui::LinkButton *details = nullptr;
	Advisor::Advice advice;
	std::vector<Advisor::Line> lines;
	QString status;
	QString memo;
	std::set<int> why;
	bool detailsShown = false;
	bool picked = false;
};

void Render(not_null<WritingHost*> host, not_null<PanelState*> state);

// The click that asks for it may come from a widget Render() deletes.
void RenderLater(not_null<WritingHost*> host, not_null<PanelState*> state) {
	crl::on_main(state->panel, [=] {
		Render(host, state);
	});
}

Ui::FlatLabel *AddLabel(
		not_null<PanelState*> state,
		const QString &text,
		const style::FlatLabel &st,
		int top) {
	const auto padding = st::historySendPadding;
	const auto label = state->body->add(
		object_ptr<Ui::FlatLabel>(state->body, text, st),
		QMargins(2 * padding, top, 2 * padding, 0));
	label->setSelectable(true);
	state->blocks.push_back(label);
	return label;
}

void AddSection(
		not_null<PanelState*> state,
		const QString &title,
		const QString &text) {
	if (text.isEmpty()) {
		return;
	}
	const auto padding = st::historySendPadding;
	AddLabel(state, title, st::luckgramAiSubTextLabel, padding);
	AddLabel(state, text, st::luckgramAiTextLabel, padding / 2);
}

[[nodiscard]] QString Bullets(const QStringList &rows) {
	auto result = QStringList();
	for (const auto &row : rows) {
		result.push_back(QString::fromUtf8("• ") + row);
	}
	return result.join(QChar('\n'));
}

void AddReply(
		not_null<WritingHost*> host,
		not_null<PanelState*> state,
		int index) {
	const auto padding = st::historySendPadding;
	const auto &reply = state->advice.replies[index];
	const auto card = state->body->add(
		object_ptr<Ui::VerticalLayout>(state->body),
		QMargins(2 * padding, padding, 2 * padding, 0));
	state->blocks.push_back(card);
	card->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(card);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(card->rect(), padding, padding);
	}, card->lifetime());

	const auto inner = QMargins(padding, padding, padding, 0);
	const auto pick = (!index && state->advice.replies.size() > 1)
		? Tr("军师首选", "Advisor's pick")
		: QString();
	const auto caption = (pick.isEmpty() || reply.tag.isEmpty())
		? (pick + reply.tag)
		: (pick + QString::fromUtf8(" · ") + reply.tag);
	if (!caption.isEmpty()) {
		card->add(
			object_ptr<Ui::FlatLabel>(
				card,
				caption,
				st::luckgramAiSubTextLabel),
			inner);
	}
	card->add(
		object_ptr<Ui::FlatLabel>(card, reply.text, st::luckgramAiTextLabel),
		inner)->setSelectable(true);

	const auto actions = card->add(
		object_ptr<Ui::RpWidget>(card),
		QMargins(padding, padding / 2, padding, padding));
	const auto send = Ui::CreateChild<Ui::LinkButton>(
		actions,
		Tr("发送", "Send"));
	const auto fill = Ui::CreateChild<Ui::LinkButton>(
		actions,
		Tr("填入输入框", "Use this"));
	const auto copy = Ui::CreateChild<Ui::LinkButton>(
		actions,
		Tr("复制", "Copy"));
	const auto hasWhy = !reply.why.isEmpty() || !reply.cost.isEmpty();
	const auto shown = state->why.contains(index);
	const auto why = Ui::CreateChild<Ui::LinkButton>(
		actions,
		shown ? Tr("收起理由", "Hide why") : Tr("为什么这样回", "Why this"));
	// The card is built after its parent is shown: show them explicitly.
	// A topic or a comments thread: the host sends to the chat itself,
	// so there it is fill and copy only.
	send->setVisible(!host->topicRootId());
	fill->show();
	copy->show();
	why->setVisible(hasWhy);
	actions->resize(actions->width(), fill->height());
	actions->widthValue() | rpl::on_next([=](int width) {
		auto left = 0;
		for (const auto button : { send, fill, copy, why }) {
			if (button->isHidden()) {
				continue;
			}
			button->moveToLeft(left, 0, width);
			left += button->width() + 2 * padding;
		}
	}, actions->lifetime());

	const auto text = reply.text;
	send->setClickedCallback([=] {
		if (ChatId(host) != state->peerId || host->topicRootId()) {
			return;
		}
		// My own click on this one reply sends it, like the Send button.
		// Sending clears the field: what I had written there comes back.
		const auto panel = state->panel;
		const auto mine = state->note;
		host->send({ text }, false);
		if (!mine.text.isEmpty()) {
			host->setText(mine, false);
		}
		host->hidePanel(panel);
	});
	fill->setClickedCallback([=] {
		if (ChatId(host) != state->peerId) {
			return;
		}
		// Fills the field (undo restores my text), never sends.
		host->setText({ text }, !state->picked);
		state->picked = true;
		state->undo->show();
	});
	copy->setClickedCallback([=] {
		QGuiApplication::clipboard()->setText(text);
		host->show()->showToast(Tr("已复制", "Copied"));
	});
	why->setClickedCallback([=] {
		if (!state->why.erase(index)) {
			state->why.insert(index);
		}
		RenderLater(host, state);
	});
	if (shown && hasWhy) {
		auto rows = QStringList();
		if (!reply.why.isEmpty()) {
			rows.push_back(Tr("理由：", "Why: ") + reply.why);
		}
		if (!reply.cost.isEmpty()) {
			rows.push_back(Tr("代价：", "Cost: ") + reply.cost);
		}
		card->add(
			object_ptr<Ui::FlatLabel>(
				card,
				rows.join(QChar('\n')),
				st::luckgramAiSubTextLabel),
			QMargins(padding, 0, padding, padding));
	}
}

void Render(not_null<WritingHost*> host, not_null<PanelState*> state) {
	for (const auto &block : base::take(state->blocks)) {
		delete block.data(); // VerticalLayout removes the row.
	}
	const auto padding = st::historySendPadding;
	const auto &advice = state->advice;
	const auto busy = (state->request != nullptr);
	const auto ready = !busy && !(advice == Advisor::Advice());

	if (!state->status.isEmpty()) {
		AddLabel(state, state->status, st::luckgramAiSubTextLabel, padding);
	}
	if (!advice.alert.isEmpty()) {
		AddLabel(
			state,
			advice.alert,
			st::luckgramAiTextLabel,
			padding)->setTextColorOverride(st::attentionButtonFg->c);
	}
	if (!advice.intent.isEmpty()) {
		AddSection(
			state,
			Tr("对方可能的意图", "What they may mean"),
			advice.intent);
		auto rows = QStringList();
		if (advice.confidence >= 0) {
			rows.push_back(Tr("判断把握 · ", "Confidence · ")
				+ QString::number(advice.confidence)
				+ Tr("%（模型估计）", "% (model's estimate)"));
		}
		if (!advice.basis.isEmpty()) {
			rows.push_back(Tr("依据：", "Based on: ") + advice.basis);
		}
		if (!rows.isEmpty()) {
			AddLabel(
				state,
				rows.join(QChar('\n')),
				st::luckgramAiSubTextLabel,
				padding / 2);
		}
	}
	AddSection(
		state,
		advice.strategy.isEmpty()
			? Tr("军师建议", "Advice")
			: (Tr("军师建议 · ", "Advice · ") + advice.strategy),
		advice.advice);
	for (auto i = 0, count = int(advice.replies.size()); i != count; ++i) {
		AddReply(host, state, i);
	}
	if (ready && advice.replies.empty() && !advice.intent.isEmpty()) {
		AddLabel(
			state,
			Tr("这一轮建议先不回。", "The advice is not to reply for now."),
			st::luckgramAiSubTextLabel,
			padding);
	}
	if (state->detailsShown) {
		AddSection(
			state,
			Tr("先照顾好自己的感受", "Your own feelings first"),
			advice.feeling);
		AddSection(state, Tr("已知事实", "Facts"), Bullets(advice.facts));
		AddSection(state, Tr("合理推测", "Guesses"), Bullets(advice.guesses));
		AddSection(
			state,
			Tr("仍然未知", "Still unknown"),
			Bullets(advice.unknowns));
		AddSection(state, Tr("什么时候停", "When to stop"), advice.stop);
	}
	if (!state->memo.isEmpty()) {
		AddLabel(
			state,
			Tr("已记住：", "Remembered: ") + state->memo,
			st::luckgramAiSubTextLabel,
			padding);
	}
	AddLabel(
		state,
		Tr(
			"AI 生成，可能有误。只有你点「发送」或自己发出去才会发，不会自动发送。",
			"AI generated, may be wrong. Nothing is sent unless you press "
			"Send or send it yourself."),
		st::luckgramAiSubTextLabel,
		padding);
	const auto bottom = state->body->add(object_ptr<Ui::RpWidget>(state->body));
	bottom->resize(bottom->width(), padding);
	state->blocks.push_back(bottom);

	state->forget->setVisible(!state->memo.isEmpty());
	state->again->setEnabled(!busy);
	state->rewrite->setVisible(ready && !advice.replies.empty());
	state->details->setVisible(ready && Advisor::HasDetails(advice));
	state->details->setText(state->detailsShown
		? Tr("收起分析", "Less")
		: Tr("详细分析", "Details"));
	state->body->resizeToWidth(state->scroll->width());
}

void Fail(
		not_null<WritingHost*> host,
		not_null<PanelState*> state,
		const QString &text) {
	state->request = nullptr;
	state->status = text;
	Render(host, state);
}

[[nodiscard]] ChatArgs Args(QString request) {
	auto args = ChatArgs();
	args.task = QString::fromLatin1(kTaskChat);
	args.stream = true;
	args.messages.push_back({ u"user"_q, std::move(request) });
	return args;
}

[[nodiscard]] int InputLimit() {
	return int(Settings::RemoteNumber(
		u"ai.max_input_chars"_q,
		kDefaultMaxInputChars));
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
	const auto memory = Advisor::Memory{
		.on = MemoryEnabled(),
		.previous = LoadMemo(host, peerId),
	};
	state->advice = Advisor::Advice();
	state->why.clear();
	state->detailsShown = false;
	state->memo = memory.previous;
	state->lines = Lines(history, host->topicRootId());
	state->status = Tr("正在看这段聊天…", "Reading the chat…");

	const auto panel = state->panel;
	state->request = Chat(
		Args(Advisor::Request(
			state->lines,
			state->note.text,
			Me(),
			InputLimit(),
			memory)),
		crl::guard(panel, [=](QString, QString soFar) {
			const auto status = Tr("正在分析…已写 ", "Thinking… ")
				+ QString::number((soFar.size() / 50) * 50)
				+ Tr(" 字", " characters");
			if (state->status != status) {
				state->status = status;
				Render(host, state);
			}
		}),
		crl::guard(panel, [=](QString text) {
			state->request = nullptr;
			state->advice = Advisor::Parse(text);
			state->status = (state->advice == Advisor::Advice())
				? Tr("没有得到建议，请重新分析", "No advice. Please try again")
				: QString();
			if (memory.on && !state->advice.memo.isEmpty()) {
				SaveMemo(host, peerId, state->advice.memo);
				state->memo = LoadMemo(host, peerId);
			}
			Render(host, state);
		}),
		crl::guard(panel, [=](Api::Error error) {
			Fail(host, state, Api::ErrorText(error.code));
		}));
	Render(host, state);
}

void Rewrite(not_null<WritingHost*> host, not_null<PanelState*> state) {
	if (state->request || state->advice.replies.empty()) {
		return;
	} else if (ChatId(host) != state->peerId) {
		host->hidePanel(state->panel);
		return;
	}
	state->status = Tr("正在改得更像你…", "Rewriting in your voice…");
	const auto panel = state->panel;
	state->request = Chat(
		Args(Advisor::RewriteRequest(
			state->lines,
			Me(),
			InputLimit(),
			state->advice)),
		crl::guard(panel, [=](QString, QString) {
		}),
		crl::guard(panel, [=](QString text) {
			state->request = nullptr;
			auto replies = Advisor::ParseReplies(text);
			if (replies.empty()) {
				state->status = Tr(
					"改写没有返回候选，已保留原回复",
					"No rewrite came back; the replies are unchanged");
			} else {
				state->status = QString();
				state->advice.replies = std::move(replies);
				state->why.clear();
			}
			Render(host, state);
		}),
		crl::guard(panel, [=](Api::Error error) {
			Fail(host, state, Api::ErrorText(error.code));
		}));
	Render(host, state);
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
	const auto history = host->history();
	const auto header = raw->add(object_ptr<Ui::RpWidget>(raw));
	header->resize(header->width(), st::historyReplyHeight * 3 / 4);
	const auto title = Ui::CreateChild<Ui::FlatLabel>(
		header,
		Tr("关系军师", "Relationship advisor")
			+ (history
				? (QString::fromUtf8(" · ") + history->peer->shortName())
				: QString()),
		st::defaultSubTextLabel);
	state->undo = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("撤销填入", "Undo"));
	state->undo->hide();
	state->forget = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("忘记备注", "Forget"));
	state->forget->hide();
	const auto close = Ui::CreateChild<Ui::LinkButton>(header, u"✕"_q);
	header->widthValue() | rpl::on_next([=](int width) {
		const auto top = [&](not_null<QWidget*> w) {
			return (header->height() - w->height()) / 2;
		};
		auto right = 2 * padding;
		close->moveToRight(right, top(close), width);
		right += close->width() + 2 * padding;
		state->undo->moveToRight(right, top(state->undo), width);
		right += state->undo->width() + 2 * padding;
		state->forget->moveToRight(right, top(state->forget), width);
		title->moveToLeft(2 * padding, top(title), width);
	}, header->lifetime());

	// Ui::ScrollArea isn't a Ui::RpWidget, so it lives in a plain row.
	state->scrollWrap = raw->add(object_ptr<Ui::RpWidget>(raw));
	state->scroll = Ui::CreateChild<Ui::ScrollArea>(
		state->scrollWrap,
		st::defaultSolidScroll);
	state->body = state->scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(state->scroll));
	state->body->heightValue() | rpl::on_next([=](int height) {
		const auto max = style::ConvertScale(kMaxBodyHeight);
		const auto shown = std::min(height, max);
		state->scrollWrap->resize(state->scrollWrap->width(), shown);
		state->scroll->resize(state->scrollWrap->width(), shown);
	}, state->body->lifetime());
	state->scrollWrap->widthValue() | rpl::on_next([=](int width) {
		state->scroll->resize(width, state->scrollWrap->height());
	}, state->scrollWrap->lifetime());
	state->scroll->widthValue() | rpl::on_next([=](int width) {
		state->body->resizeToWidth(width);
	}, state->scroll->lifetime());

	const auto footer = raw->add(object_ptr<Ui::RpWidget>(raw));
	footer->resize(footer->width(), st::historyReplyHeight * 3 / 4);
	state->again = Ui::CreateChild<Ui::LinkButton>(
		footer,
		Tr("重新分析", "Analyse again"));
	state->rewrite = Ui::CreateChild<Ui::LinkButton>(
		footer,
		Tr("更像我一点", "More like me"));
	state->details = Ui::CreateChild<Ui::LinkButton>(
		footer,
		Tr("详细分析", "Details"));
	state->rewrite->hide();
	state->details->hide();
	footer->widthValue() | rpl::on_next([=](int width) {
		auto left = 2 * padding;
		for (const auto button : {
			state->again,
			state->rewrite,
			state->details,
		}) {
			button->moveToLeft(
				left,
				(footer->height() - button->height()) / 2,
				width);
			left += button->width() + 3 * padding;
		}
	}, footer->lifetime());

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
		state->memo = QString();
		Render(host, state);
	});
	state->again->setClickedCallback([=] {
		Generate(host, state);
	});
	state->rewrite->setClickedCallback([=] {
		Rewrite(host, state);
	});
	state->details->setClickedCallback([=] {
		state->detailsShown = !state->detailsShown;
		Render(host, state);
	});
	close->setClickedCallback([=] {
		host->hidePanel(raw);
	});

	host->showPanel(std::move(panel));
	// Tall: the latest messages stay visible above it where the host can.
	Luckgram::Compose::ReservePanelSpace(raw);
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
