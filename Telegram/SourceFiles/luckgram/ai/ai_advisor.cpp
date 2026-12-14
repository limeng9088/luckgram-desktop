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
#include "base/flat_map.h"
#include "base/weak_ptr.h"
#include "luckgram/ai/ai_advisor_logic.h"
#include "luckgram/ai/ai_advisor_skill.h"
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
#include "window/section_memento.h"
#include "window/section_widget.h"
#include "window/window_adaptive.h"
#include "window/window_session_controller.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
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

[[nodiscard]] QString BookName() {
	return u"ai_advisor_portraits"_q;
}

// One line per chat, before the portraits.
[[nodiscard]] QString OldMemosName() {
	return u"ai_advisor_memos"_q;
}

[[nodiscard]] qint64 ChatId(not_null<WritingHost*> host) {
	const auto history = host->history();
	return history ? qint64(history->peer->id.value) : 0;
}

// Nothing is read or kept unless I agreed to it.
[[nodiscard]] Advisor::Book LoadBook(not_null<WritingHost*> host) {
	return MemoryEnabled()
		? Advisor::ParseBook(Storage::ReadAccount(host->session(), BookName()))
		: Advisor::Book();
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
constexpr auto kProfileFieldHeight = 110;

enum class Page {
	Advice,
	Portrait,
	License,
};

struct PanelState {
	Api::RequestPtr request;
	TextWithTags note;
	qint64 peerId = 0;
	base::weak_ptr<WritingHost> host; // May die before a side column.
	Fn<void()> close;
	Fn<void()> resized;
	int fillHeight = 0; // The side column: the body takes what is left.
	bool column = false;
	Ui::RpWidget *panel = nullptr;
	Ui::RpWidget *scrollWrap = nullptr;
	Ui::ScrollArea *scroll = nullptr;
	Ui::VerticalLayout *body = nullptr;
	std::vector<QPointer<Ui::RpWidget>> blocks;
	QPointer<Ui::InputField> aboutMe;
	QPointer<Ui::InputField> aboutThem;
	Ui::LinkButton *undo = nullptr;
	Ui::LinkButton *again = nullptr;
	Ui::LinkButton *profile = nullptr;
	Advisor::Advice advice;
	std::vector<Advisor::Line> lines;
	QStringList references;
	QString status;
	QString me; // What I wrote about myself.
	Advisor::Portrait portrait; // This person's; kept only if I agreed.
	std::set<int> more;
	Page page = Page::Advice;
	bool updated = false; // This analysis changed the portrait.
	bool picked = false;
	bool declined = false; // Said no to keeping it: not asked again here.
};

struct Link {
	QString text;
	Fn<void()> callback;
};

void Render(not_null<WritingHost*> host, not_null<PanelState*> state);
void Generate(not_null<WritingHost*> host, not_null<PanelState*> state);

// The click that asks for it may come from a widget Render() deletes.
void RenderLater(not_null<WritingHost*> host, not_null<PanelState*> state) {
	crl::on_main(state->panel, [=] {
		if (state->host.get()) {
			Render(host, state);
		}
	});
}

void Persist(not_null<WritingHost*> host, not_null<PanelState*> state) {
	if (!MemoryEnabled() || !state->peerId) {
		return;
	}
	const auto session = host->session();
	auto book = LoadBook(host);
	book.me = Advisor::CleanProfile(state->me);
	state->portrait.peerId = state->peerId;
	state->portrait.date = QDateTime::currentSecsSinceEpoch();
	Advisor::PutPortrait(book, state->portrait);
	Storage::WriteAccount(session, BookName(), Advisor::SerializeBook(book));
	Storage::RemoveAccount(session, OldMemosName());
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

[[nodiscard]] QString Labeled(const QString &label, const QString &text) {
	return text.isEmpty() ? QString() : (label + text);
}

[[nodiscard]] QString Rows(QStringList rows) {
	rows.removeAll(QString());
	return rows.join(QChar('\n'));
}

// A row of text links. They are created after the panel is shown, so each
// one is shown explicitly.
Ui::RpWidget *AddLinks(
		not_null<PanelState*> state,
		not_null<Ui::VerticalLayout*> to,
		const QMargins &margins,
		std::vector<Link> links) {
	const auto padding = st::historySendPadding;
	const auto row = to->add(object_ptr<Ui::RpWidget>(to), margins);
	auto buttons = std::vector<not_null<Ui::LinkButton*>>();
	for (auto &link : links) {
		const auto button = Ui::CreateChild<Ui::LinkButton>(row, link.text);
		button->setClickedCallback([=, callback = std::move(link.callback)] {
			if (state->host.get()) {
				callback();
			}
		});
		button->show();
		buttons.push_back(button);
	}
	if (!buttons.empty()) {
		row->resize(row->width(), buttons.front()->height());
	}
	row->widthValue() | rpl::on_next([=](int width) {
		auto left = 0;
		for (const auto &button : buttons) {
			button->moveToLeft(left, 0, width);
			left += button->width() + 2 * padding;
		}
	}, row->lifetime());
	return row;
}

void AddBodyLinks(
		not_null<PanelState*> state,
		std::vector<Link> links) {
	const auto padding = st::historySendPadding;
	state->blocks.push_back(AddLinks(
		state,
		state->body,
		QMargins(2 * padding, padding / 2, 2 * padding, 0),
		std::move(links)));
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
		? Tr("首选", "First choice")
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

	const auto details = Rows({
		Labeled(Tr("时机：", "When: "), reply.when),
		Labeled(Tr("代价：", "Cost: "), reply.cost),
		Labeled(Tr("后续：", "Then: "), reply.next),
	});
	const auto shown = state->more.contains(index);
	const auto text = reply.text;
	auto links = std::vector<Link>();
	// A topic or a comments thread: the host sends to the chat itself,
	// so there it is fill and copy only.
	if (!host->topicRootId()) {
		links.push_back({ Tr("发送", "Send"), [=] {
			if (ChatId(host) != state->peerId || host->topicRootId()) {
				return;
			}
			// My own click on this one reply sends it, like the Send
			// button. Sending clears the field: my own text comes back.
			const auto mine = state->note;
			const auto close = state->column ? Fn<void()>() : state->close;
			host->send({ text }, false);
			if (!mine.text.isEmpty()) {
				host->setText(mine, false);
			}
			if (close) {
				close();
			} else {
				host->show()->showToast(Tr("已发送", "Sent"));
			}
		} });
	}
	links.push_back({ Tr("填入输入框", "Use this"), [=] {
		if (ChatId(host) != state->peerId) {
			return;
		}
		// Fills the field (undo restores my text), never sends.
		host->setText({ text }, !state->picked);
		state->picked = true;
		state->undo->show();
	} });
	links.push_back({ Tr("复制", "Copy"), [=] {
		QGuiApplication::clipboard()->setText(text);
		host->show()->showToast(Tr("已复制", "Copied"));
	} });
	if (!details.isEmpty()) {
		links.push_back({
			shown ? Tr("收起", "Less") : Tr("时机与后续", "When and then"),
			[=] {
				if (!state->more.erase(index)) {
					state->more.insert(index);
				}
				RenderLater(host, state);
			},
		});
	}
	AddLinks(
		state,
		card,
		QMargins(padding, padding / 2, padding, padding),
		std::move(links));
	if (shown && !details.isEmpty()) {
		card->add(
			object_ptr<Ui::FlatLabel>(
				card,
				details,
				st::luckgramAiSubTextLabel),
			QMargins(padding, 0, padding, padding));
	}
}

[[nodiscard]] QString ReferenceNames(const QStringList &paths) {
	auto names = QStringList();
	for (const auto &path : paths) {
		auto name = path.mid(path.lastIndexOf(QChar('/')) + 1);
		if (name.endsWith(u".md"_q)) {
			name.chop(3);
		}
		names.push_back(name);
	}
	return names.join(Tr("、", ", "));
}

// The skill's one sentence of consent, before anything is kept.
void AddConsent(not_null<WritingHost*> host, not_null<PanelState*> state) {
	const auto padding = st::historySendPadding;
	AddLabel(
		state,
		Tr(
			"是否允许狗头军师在本机保存精简关系档案？同意后会自动更新，"
			"每次提示变更，可随时查看、撤销或删除。",
			"Let the advisor keep a short relationship profile on this "
			"computer? It updates itself, tells you each change, and you "
			"can see, undo or delete it at any time."),
		st::luckgramAiSubTextLabel,
		padding);
	AddBodyLinks(state, {
		{ Tr("允许", "Allow"), [=] {
			Settings::SetEnabled(
				QString::fromLatin1(Features::kAiAdvisorMemory),
				true);
			Persist(host, state);
			RenderLater(host, state);
		} },
		{ Tr("不用", "No"), [=] {
			state->declined = true;
			RenderLater(host, state);
		} },
	});
}

void RenderPortrait(
		not_null<WritingHost*> host,
		not_null<PanelState*> state) {
	const auto padding = st::historySendPadding;
	const auto margins = QMargins(2 * padding, padding / 2, 2 * padding, 0);
	const auto addField = [&](const QString &text) {
		const auto field = state->body->add(
			object_ptr<Ui::InputField>(
				state->body,
				st::defaultInputField,
				Ui::InputField::Mode::MultiLine,
				rpl::single(Tr(
					"不知道可留空，也可以直接讲故事",
					"Leave blank what you don't know, or just tell the story"))),
			margins);
		field->setMaxHeight(style::ConvertScale(kProfileFieldHeight));
		field->setText(text);
		state->blocks.push_back(field);
		return field;
	};
	AddLabel(
		state,
		Tr(
			"你：MBTI / 主观综合评分 0–100 / 主要优势和短板",
			"You: MBTI / your own overall score 0–100 / strengths and "
			"weak points"),
		st::luckgramAiSubTextLabel,
		padding);
	state->aboutMe = addField(state->me);
	AddLabel(
		state,
		Tr(
			"对方和这段关系：称呼 / MBTI / 主观综合评分 0–100 / 当前关系；"
			"怎么认识、发展多久、最近三件关键事件；你的目标（推进、确认、修复、"
			"比较选择还是退出）",
			"Them and the two of you: name / MBTI / your own overall score "
			"0–100 / where you stand; how you met, how long, the last three "
			"key events; your goal"),
		st::luckgramAiSubTextLabel,
		padding);
	state->aboutThem = addField(state->portrait.mine);

	const auto learned = Advisor::LearnedText(state->portrait.learned);
	AddSection(
		state,
		Tr(
			"军师学到的（每次分析后自动补充和修正）",
			"What the advisor learned (updated after every analysis)"),
		learned.isEmpty()
			? Tr("还没有，分析一次就会开始记。", "Nothing yet.")
			: learned);
	const auto save = [=] {
		if (state->aboutMe) {
			state->me = state->aboutMe->getLastText();
		}
		if (state->aboutThem) {
			state->portrait.mine = Advisor::CleanProfile(
				state->aboutThem->getLastText());
		}
		Persist(host, state);
	};
	auto links = std::vector<Link>{
		{ Tr("保存并重新分析", "Save and analyse"), [=] {
			save();
			state->page = Page::Advice;
			crl::on_main(state->panel, [=] {
				if (state->host.get()) {
					Generate(host, state);
				}
			});
		} },
		{ Tr("返回", "Back"), [=] {
			state->page = Page::Advice;
			RenderLater(host, state);
		} },
	};
	if (!learned.isEmpty()) {
		links.push_back({ Tr("清空学到的", "Clear what was learned"), [=] {
			save();
			state->portrait.learned = Advisor::Learned();
			state->portrait.before = Advisor::Learned();
			state->portrait.canUndo = false;
			state->portrait.change = QString();
			Persist(host, state);
			RenderLater(host, state);
		} });
	}
	links.push_back({ Tr("开源许可", "Licence"), [=] {
		state->page = Page::License;
		RenderLater(host, state);
	} });
	AddBodyLinks(state, std::move(links));
	if (!MemoryEnabled()) {
		AddLabel(
			state,
			Tr(
				"还没有允许保存：这些内容只在这一次面板里有效，关掉就没有了。",
				"Not allowed to keep yet: this lasts only while the panel "
				"is open."),
			st::luckgramAiSubTextLabel,
			padding);
		AddBodyLinks(state, {
			{ Tr("允许在本机保存", "Allow keeping it here"), [=] {
				save();
				Settings::SetEnabled(
					QString::fromLatin1(Features::kAiAdvisorMemory),
					true);
				Persist(host, state);
				RenderLater(host, state);
			} },
		});
	}
}

void RenderAdvice(
		not_null<WritingHost*> host,
		not_null<PanelState*> state) {
	const auto padding = st::historySendPadding;
	const auto &advice = state->advice;
	const auto busy = (state->request != nullptr);
	const auto ready = !busy && !(advice == Advisor::Advice());

	if (!state->status.isEmpty()) {
		AddLabel(state, state->status, st::luckgramAiSubTextLabel, padding);
	}
	if (ready && state->me.isEmpty() && state->portrait.mine.isEmpty()) {
		AddLabel(
			state,
			Tr(
				"还没有建档，军师先按聊天判断。点下面「画像」补充你和对方的情况会更准。",
				"No profile yet: this goes by the chat alone. \"Profile\" "
				"below makes it better."),
			st::luckgramAiSubTextLabel,
			padding);
	}
	if (!advice.alert.isEmpty()) {
		AddLabel(
			state,
			advice.alert,
			st::luckgramAiTextLabel,
			padding)->setTextColorOverride(st::attentionButtonFg->c);
	}
	// The skill's five steps, in its order.
	AddSection(state, Tr("一、情绪落地", "1. Feelings first"), advice.feeling);
	AddSection(
		state,
		Tr("二、事实拆分 · 已知事实", "2. Facts"),
		Bullets(advice.facts));
	AddSection(state, Tr("合理推测", "Guesses"), Bullets(advice.guesses));
	AddSection(
		state,
		Tr("关键未知", "Still unknown"),
		Bullets(advice.unknowns));
	AddSection(
		state,
		Tr("三、利益判断", "3. What serves you"),
		advice.judgment);
	AddSection(
		state,
		Tr("四、明确建议", "4. The advice"),
		Rows({ advice.pick, Bullets(advice.reasons) }));
	for (auto i = 0, count = int(advice.replies.size()); i != count; ++i) {
		AddReply(host, state, i);
	}
	if (ready && advice.replies.empty() && !advice.pick.isEmpty()) {
		AddLabel(
			state,
			Tr("这一轮没有建议发的话。", "Nothing to send this round."),
			st::luckgramAiSubTextLabel,
			padding);
	}
	AddSection(
		state,
		Tr("五、行动收束", "5. What now"),
		Rows({
			Labeled(Tr("现在做：", "Now: "), advice.action),
			Labeled(Tr("观察与停止：", "Watch and stop: "), advice.window),
			Labeled(Tr("回来告诉我：", "Come back with: "), advice.signal),
		}));
	if (!advice.questions.isEmpty()) {
		AddSection(
			state,
			Tr("军师想问你", "The advisor asks"),
			Bullets(advice.questions));
		AddLabel(
			state,
			Tr(
				"在「画像」里补充，或把回答写在输入框里再点「重新分析」。",
				"Answer in \"Profile\", or write it in the field and "
				"analyse again."),
			st::luckgramAiSubTextLabel,
			padding / 2);
	}
	if (ready) {
		if (state->updated && state->portrait.canUndo) {
			AddLabel(
				state,
				Tr("画像更新：", "Profile updated: ")
					+ (state->portrait.change.isEmpty()
						? Tr("已按这次分析补充", "from this analysis")
						: state->portrait.change)
					+ (MemoryEnabled()
						? QString()
						: Tr("（未保存）", " (not kept)")),
				st::luckgramAiSubTextLabel,
				padding);
			AddBodyLinks(state, {
				{ Tr("撤销这次更新", "Undo this update"), [=] {
					state->updated = false;
					Advisor::UndoLearn(state->portrait);
					Persist(host, state);
					RenderLater(host, state);
				} },
				{ Tr("看画像", "See the profile"), [=] {
					state->page = Page::Portrait;
					RenderLater(host, state);
				} },
			});
		}
		if (!MemoryEnabled()
			&& !state->declined
			&& !state->portrait.empty()) {
			AddConsent(host, state);
		}
		if (!state->references.isEmpty()) {
			AddLabel(
				state,
				Tr("本次参考：", "References: ")
					+ ReferenceNames(state->references),
				st::luckgramAiSubTextLabel,
				padding);
		}
	}
}

// The skill's copyright and permission notice, as MIT asks.
void RenderLicense(
		not_null<WritingHost*> host,
		not_null<PanelState*> state) {
	const auto padding = st::historySendPadding;
	AddLabel(
		state,
		u"goutoujunshi · https://github.com/shengjidaguai-china/goutoujunshi"_q,
		st::luckgramAiSubTextLabel,
		padding);
	AddLabel(
		state,
		Advisor::Skill::License(),
		st::luckgramAiSubTextLabel,
		padding);
	AddBodyLinks(state, {
		{ Tr("返回", "Back"), [=] {
			state->page = Page::Portrait;
			RenderLater(host, state);
		} },
	});
}

void Render(not_null<WritingHost*> host, not_null<PanelState*> state) {
	for (const auto &block : base::take(state->blocks)) {
		delete block.data(); // VerticalLayout removes the row.
	}
	const auto padding = st::historySendPadding;
	const auto portrait = (state->page != Page::Advice);
	if (state->page == Page::License) {
		RenderLicense(host, state);
	} else if (portrait) {
		RenderPortrait(host, state);
	} else {
		RenderAdvice(host, state);
	}
	const auto bottom = state->body->add(object_ptr<Ui::RpWidget>(state->body));
	bottom->resize(bottom->width(), padding);
	state->blocks.push_back(bottom);

	const auto busy = (state->request != nullptr);
	state->again->setVisible(!portrait);
	state->again->setEnabled(!busy);
	state->profile->setVisible(!portrait && !busy);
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

[[nodiscard]] Advisor::Background BackgroundOf(not_null<PanelState*> state) {
	return {
		.me = state->me,
		.them = state->portrait.mine,
		.learned = state->portrait.learned,
		.saved = MemoryEnabled(),
	};
}

// Step two: the skill, the chosen references, the five steps.
void Analyse(not_null<WritingHost*> host, not_null<PanelState*> state) {
	state->status = Tr("正在按狗头军师分析…", "Analysing…");
	const auto panel = state->panel;
	state->request = Chat(
		Args(Advisor::Request(
			state->lines,
			state->note.text,
			Me(),
			InputLimit(),
			BackgroundOf(state),
			state->references)),
		crl::guard(panel, [=](QString, QString soFar) {
			if (!state->host.get()) {
				return;
			}
			const auto status = Tr("正在按狗头军师分析…已写 ", "Analysing… ")
				+ QString::number((soFar.size() / 50) * 50)
				+ Tr(" 字", " characters");
			if (state->status != status) {
				state->status = status;
				Render(host, state);
			}
		}),
		crl::guard(panel, [=](QString text) {
			state->request = nullptr;
			if (!state->host.get()) {
				return;
			}
			state->advice = Advisor::Parse(text);
			state->status = (state->advice == Advisor::Advice())
				? Tr("没有得到建议，请重新分析", "No advice. Please try again")
				: QString();
			if (state->advice.hasLearned) {
				// The portrait grows with every analysis.
				const auto before = state->portrait.learned;
				Advisor::Learn(
					state->portrait,
					state->advice.learned,
					state->advice.change);
				state->updated = !(before == state->portrait.learned);
				Persist(host, state);
			}
			Render(host, state);
		}),
		crl::guard(panel, [=](Api::Error error) {
			if (state->host.get()) {
				Fail(host, state, Api::ErrorText(error.code));
			} else {
				state->request = nullptr;
			}
		}));
	Render(host, state);
}

// Step one, the skill's 按需加载: which references this problem needs.
void Generate(not_null<WritingHost*> host, not_null<PanelState*> state) {
	if (const auto request = base::take(state->request)) {
		request->cancel();
	}
	const auto history = host->history();
	if (!history || ChatId(host) != state->peerId) {
		state->close();
		return;
	}
	state->advice = Advisor::Advice();
	state->references = QStringList();
	state->updated = false;
	state->more.clear();
	state->page = Page::Advice;
	state->lines = Lines(history, host->topicRootId());
	state->status = Tr(
		"正在看这段聊天，挑需要的参考…",
		"Reading the chat, choosing references…");

	const auto panel = state->panel;
	state->request = Chat(
		Args(Advisor::RouteRequest(
			state->lines,
			state->note.text,
			Me(),
			InputLimit(),
			BackgroundOf(state))),
		crl::guard(panel, [=](QString, QString) {
		}),
		crl::guard(panel, [=](QString text) {
			state->request = nullptr;
			if (!state->host.get()) {
				return;
			}
			state->references = Advisor::ParseRoute(text);
			Analyse(host, state);
		}),
		crl::guard(panel, [=](Api::Error error) {
			if (state->host.get()) {
				Fail(host, state, Api::ErrorText(error.code));
			} else {
				state->request = nullptr;
			}
		}));
	Render(host, state);
}

struct Built {
	object_ptr<Ui::VerticalLayout> widget;
	not_null<PanelState*> state;
	Fn<void(int)> setHeight; // The side column gives the whole height.
};

// The same content above the field (it sizes itself) and in the side column
// (it takes the column's height).
[[nodiscard]] Built BuildPanel(
		not_null<WritingHost*> host,
		bool column,
		Fn<void(not_null<Ui::RpWidget*>)> closePanel) {
	auto panel = object_ptr<Ui::VerticalLayout>((QWidget*)nullptr);
	const auto raw = panel.data();
	const auto state = raw->lifetime().make_state<PanelState>();
	state->host = base::make_weak(host.get());
	state->column = column;
	state->close = [=] {
		closePanel(raw);
	};
	state->note = host->text();
	state->peerId = ChatId(host);
	state->panel = raw;
	{
		const auto book = LoadBook(host);
		state->me = book.me;
		state->portrait = Advisor::FindPortrait(book, state->peerId);
	}
	raw->lifetime().add([=] {
		if (const auto request = base::take(state->request)) {
			request->cancel();
		}
	});
	raw->paintRequest() | rpl::on_next([=](QRect clip) {
		auto p = QPainter(raw);
		p.fillRect(clip, st::historyComposeAreaBg);
		if (!column) {
			p.fillRect(0, 0, raw->width(), st::lineWidth, st::shadowFg);
		}
	}, raw->lifetime());

	const auto padding = st::historySendPadding;
	const auto history = host->history();
	const auto header = raw->add(object_ptr<Ui::RpWidget>(raw));
	header->resize(header->width(), st::historyReplyHeight * 3 / 4);
	const auto title = Ui::CreateChild<Ui::FlatLabel>(
		header,
		Tr("狗头军师", "Advisor")
			+ (history
				? (QString::fromUtf8(" · ") + history->peer->shortName())
				: QString()),
		st::defaultSubTextLabel);
	state->undo = Ui::CreateChild<Ui::LinkButton>(
		header,
		Tr("撤销填入", "Undo"));
	state->undo->hide();
	const auto close = Ui::CreateChild<Ui::LinkButton>(header, u"✕"_q);
	header->widthValue() | rpl::on_next([=](int width) {
		const auto top = [&](not_null<QWidget*> w) {
			return (header->height() - w->height()) / 2;
		};
		auto right = 2 * padding;
		close->moveToRight(right, top(close), width);
		right += close->width() + 2 * padding;
		state->undo->moveToRight(right, top(state->undo), width);
		title->moveToLeft(2 * padding, top(title), width);
	}, header->lifetime());

	// Ui::ScrollArea isn't a Ui::RpWidget, so it lives in a plain row.
	state->scrollWrap = raw->add(object_ptr<Ui::RpWidget>(raw));
	state->scroll = Ui::CreateChild<Ui::ScrollArea>(
		state->scrollWrap,
		st::defaultSolidScroll);
	state->body = state->scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(state->scroll));
	state->resized = [=] {
		const auto max = style::ConvertScale(kMaxBodyHeight);
		const auto shown = (state->fillHeight > 0)
			? state->fillHeight
			: std::min(state->body->height(), max);
		state->scrollWrap->resize(state->scrollWrap->width(), shown);
		state->scroll->resize(state->scrollWrap->width(), shown);
	};
	state->body->heightValue() | rpl::on_next([=] {
		state->resized();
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
	state->profile = Ui::CreateChild<Ui::LinkButton>(
		footer,
		Tr("画像", "Profile"));
	footer->widthValue() | rpl::on_next([=](int width) {
		auto left = 2 * padding;
		for (const auto button : { state->again, state->profile }) {
			button->moveToLeft(
				left,
				(footer->height() - button->height()) / 2,
				width);
			left += button->width() + 3 * padding;
		}
	}, footer->lifetime());

	state->undo->setClickedCallback([=] {
		if (!state->host.get() || ChatId(host) != state->peerId) {
			return;
		}
		host->undo();
		state->picked = false;
		state->undo->hide();
	});
	state->again->setClickedCallback([=] {
		if (!state->host.get()) {
			state->close();
			return;
		}
		// What I wrote in the field since is my note for this round,
		// unless it is a reply I filled in from here.
		if (!state->picked && ChatId(host) == state->peerId) {
			state->note = host->text();
		}
		Generate(host, state);
	});
	state->profile->setClickedCallback([=] {
		if (state->host.get()) {
			state->page = Page::Portrait;
			Render(host, state);
		}
	});
	close->setClickedCallback([=] {
		state->close();
	});

	const auto headerHeight = header->height();
	const auto footerHeight = footer->height();
	auto setHeight = [=](int height) {
		state->fillHeight = std::max(
			height - headerHeight - footerHeight,
			st::historyReplyHeight);
		state->resized();
	};
	return { std::move(panel), state, std::move(setHeight) };
}

class ColumnSection;

// The window keeps three columns for the advisor from the moment it is
// asked for (nullptr) and while its section lives.
[[nodiscard]] auto &ColumnsWanted() {
	static auto result = base::flat_map<
		const Window::SessionController*,
		ColumnSection*>();
	return result;
}

void SetColumn(
		const Window::SessionController *controller,
		ColumnSection *section) {
	auto &map = ColumnsWanted();
	const auto i = map.find(controller);
	if (i != end(map)) {
		i->second = section;
	} else {
		map.emplace(controller, section);
	}
}

[[nodiscard]] ColumnSection *ColumnOf(
		const Window::SessionController *controller) {
	const auto &map = ColumnsWanted();
	const auto i = map.find(controller);
	return (i != end(map)) ? i->second : nullptr;
}

// After the click that asks for it: it destroys the column.
void CloseColumn(not_null<Window::SessionController*> controller, bool other) {
	crl::on_main(controller.get(), [=] {
		if (!ColumnsWanted().contains(controller.get())) {
			return;
		}
		const auto peer = controller->activeChatCurrent().peer();
		if (other && peer) {
			// The info column was there before us: it comes back.
			ColumnsWanted().remove(controller.get());
			controller->showPeerInfo(
				peer,
				Window::SectionShow().withThirdColumn());
		} else {
			// Shrinks the window back while the layout is still ours.
			controller->closeThirdSection();
			ColumnsWanted().remove(controller.get());
			controller->updateColumnLayout();
		}
	});
}

// The advisor as the window's third column, like the info column: the chat
// stays whole beside it.
class ColumnSection final : public Window::SectionWidget {
public:
	ColumnSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		base::weak_ptr<WritingHost> host,
		bool other);
	~ColumnSection();

	bool showInternal(
			not_null<Window::SectionMemento*> memento,
			const Window::SectionShow &params) override {
		return false;
	}
	bool forceAnimateBack() const override {
		return true;
	}
	bool floatPlayerHandleWheelEvent(QEvent *e) override {
		return false;
	}
	QRect floatPlayerAvailableRect() override {
		return QRect(mapToGlobal(QPoint()), size());
	}

	// Asked for again while it is open: the same column, a new analysis.
	void again();

protected:
	void resizeEvent(QResizeEvent *e) override;

private:
	QPointer<Ui::VerticalLayout> _content;
	Fn<void(int)> _setHeight;
	Fn<void()> _again;

};

class ColumnMemento final : public Window::SectionMemento {
public:
	ColumnMemento(base::weak_ptr<WritingHost> host, bool other)
	: _host(std::move(host))
	, _other(other) {
	}

	object_ptr<Window::SectionWidget> createWidget(
			QWidget *parent,
			not_null<Window::SessionController*> controller,
			Window::Column column,
			const QRect &geometry) override {
		auto result = object_ptr<ColumnSection>(
			parent,
			controller,
			_host,
			_other);
		result->setGeometry(geometry);
		return result;
	}

private:
	const base::weak_ptr<WritingHost> _host;
	const bool _other = false;

};

ColumnSection::ColumnSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	base::weak_ptr<WritingHost> host,
	bool other)
: Window::SectionWidget(parent, controller) {
	const auto close = [=] {
		CloseColumn(controller, other);
	};
	if (const auto strong = host.get()) {
		auto built = BuildPanel(strong, true, [=](not_null<Ui::RpWidget*>) {
			close();
		});
		_content = built.widget.release();
		_content->setParent(this);
		_content->show();
		_setHeight = std::move(built.setHeight);
		const auto state = built.state;
		_again = crl::guard(_content.data(), [=] {
			if (const auto alive = state->host.get()) {
				if (!state->picked && ChatId(alive) == state->peerId) {
					state->note = alive->text();
				}
				Generate(alive, state);
			}
		});
		Generate(strong, state);
	}
	SetColumn(controller.get(), this);
	// It is about one chat: another one closes it.
	controller->activeChatChanges() | rpl::on_next([=] {
		close();
	}, lifetime());
}

ColumnSection::~ColumnSection() {
	// Replaced by the info column, or the window got narrow.
	// Not when a newer column of ours already took the place.
	const auto raw = controller().get();
	if (ColumnOf(raw) == this) {
		ColumnsWanted().remove(raw);
		crl::on_main(raw, [=] {
			raw->updateColumnLayout();
		});
	}
}

void ColumnSection::again() {
	if (_again) {
		_again();
	}
}

void ColumnSection::resizeEvent(QResizeEvent *e) {
	if (const auto content = _content.data()) {
		content->resizeToWidth(width());
		content->moveToLeft(0, 0);
		if (_setHeight) {
			_setHeight(height());
		}
	}
}

// False when the window can not have a third column.
[[nodiscard]] bool ShowColumn(not_null<WritingHost*> host) {
	const auto controller = host->show()->resolveWindow();
	if (!controller || !controller->canShowThirdSection()) {
		return false;
	}
	const auto raw = controller;
	if (const auto shown = ColumnOf(raw)) {
		shown->again();
		return true;
	} else if (ColumnsWanted().contains(raw)) {
		return true; // Being opened right now.
	}
	// Three columns already: the info or the emoji column is there.
	const auto other = raw->adaptive().isThreeColumn();
	SetColumn(raw, nullptr);
	if (!raw->adaptive().isThreeColumn()) {
		raw->resizeForThirdSection();
		raw->updateColumnLayout();
	}
	if (raw->adaptive().isThreeColumn()) {
		raw->showSection(
			std::make_shared<ColumnMemento>(
				base::make_weak(host.get()),
				other),
			Window::SectionShow().withThirdColumn());
	}
	if (!ColumnOf(raw)) {
		// No third column after all: above the field then.
		ColumnsWanted().remove(raw);
		raw->updateColumnLayout();
		return false;
	}
	return true;
}

void ShowPanel(not_null<WritingHost*> host) {
	// Beside the chat when the window can; above the field otherwise.
	if (ShowColumn(host)) {
		return;
	}
	const auto weak = base::make_weak(host.get());
	auto built = BuildPanel(host, false, [=](not_null<Ui::RpWidget*> raw) {
		if (const auto strong = weak.get()) {
			strong->hidePanel(raw);
		}
	});
	const auto raw = built.widget.data();
	host->showPanel(std::move(built.widget));
	// Tall: the latest messages stay visible above it where the host can.
	Luckgram::Compose::ReservePanelSpace(raw);
	Generate(host, built.state);
}


} // namespace

bool AdvisorColumnWanted(const Window::SessionController *controller) {
	return ColumnsWanted().contains(controller);
}

void AdvisorMemoryToggled(bool enabled) {
	if (enabled
		|| !Core::IsAppLaunched()
		|| !Core::App().domain().started()) {
		return;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		Storage::RemoveAccount(account.get(), BookName());
		Storage::RemoveAccount(account.get(), OldMemosName());
	}
}

void RegisterAdvisorItem() {
	RegisterWritingItem({
		.id = u"ai_advisor"_q,
		.titleZh = "狗头军师",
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
