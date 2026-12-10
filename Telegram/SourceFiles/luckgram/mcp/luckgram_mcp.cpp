/*
This file is part of Luckgram Desktop, based on Telegram Desktop.

Luckgram changes are licensed under GPL-3.0 like the upstream project.
*/
#include "luckgram/mcp/luckgram_mcp.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "base/random.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/core_settings_proxy.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_participant_status.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/notify/data_notify_settings.h"
#include "data/data_user.h"
#include "dialogs/dialogs_entry.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_item.h"
#include "luckgram/luckgram_double_bottom.h"
#include "luckgram/luckgram_secure_store.h"
#include "luckgram/luckgram_settings.h"
#include "luckgram/luckgram_strings.h"
#include "luckgram/mcp/luckgram_mcp_botfather.h"
#include "luckgram/mcp/luckgram_mcp_cloud.h"
#include "luckgram/mcp/luckgram_mcp_logic.h"
#include "luckgram/mcp/luckgram_mcp_server.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/mtproto_proxy_data.h"
#include "storage/localstorage.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>

namespace Luckgram::Mcp {
namespace {

constexpr auto kTokenName = "mcp_token";
constexpr auto kPortSetting = "local_mcp_port";
constexpr auto kContactsTimeout = crl::time(15 * 1000);

struct ServerState {
	std::unique_ptr<Server> server;
	QString token;
	QString error;
	bool started = false;
	rpl::event_stream<> changes;
	rpl::lifetime lifetime;
};

[[nodiscard]] ServerState &State() {
	static auto result = ServerState();
	return result;
}

[[nodiscard]] QString NewToken() {
	auto bytes = QByteArray();
	for (auto i = 0; i != 4; ++i) {
		const auto part = base::RandomValue<uint64>();
		bytes.append(reinterpret_cast<const char*>(&part), sizeof(part));
	}
	return QString::fromLatin1(bytes.toBase64(
		QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

[[nodiscard]] std::vector<not_null<Main::Account*>> ShownAccounts() {
	auto result = std::vector<not_null<Main::Account*>>();
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& !DoubleBottom::IsAccountHidden(account.get())) {
			result.push_back(account);
		}
	}
	return result;
}

[[nodiscard]] Main::Session *SessionOf(quint64 id) {
	for (const auto account : ShownAccounts()) {
		const auto session = &account->session();
		if (quint64(session->userId().bare) == id) {
			return session;
		}
	}
	return nullptr;
}

[[nodiscard]] ToolOutcome Failed(const char *text) {
	auto result = ToolOutcome();
	result.error = QString::fromLatin1(text);
	return result;
}

// Skill "friends".
[[nodiscard]] ToolOutcome FriendsOf(
		not_null<Main::Session*> session,
		const QJsonObject &arguments) {
	const auto query = arguments.value(u"query"_q).toString();
	const auto limit = arguments.value(u"limit"_q).toInt();
	const auto offset = arguments.value(u"offset"_q).toInt();
	auto total = 0;
	auto list = QJsonArray();
	for (const auto &row : session->data().contactsList()->all()) {
		const auto history = row->history();
		const auto user = history ? history->peer->asUser() : nullptr;
		if (!user || user->isSelf()) {
			continue;
		} else if (!query.isEmpty()
			&& !user->name().contains(query, Qt::CaseInsensitive)
			&& !user->username().contains(query, Qt::CaseInsensitive)) {
			continue;
		}
		const auto index = total++;
		if (index < offset || int(list.size()) >= limit) {
			continue;
		}
		auto entry = QJsonObject();
		entry.insert(u"id"_q, QString::number(quint64(peerToUser(user->id).bare)));
		entry.insert(u"name"_q, user->name());
		if (!user->username().isEmpty()) {
			entry.insert(u"username"_q, user->username());
		}
		if (!user->phone().isEmpty()) {
			entry.insert(u"phone"_q, user->phone());
		}
		entry.insert(u"bot"_q, user->isBot());
		entry.insert(
			u"mutual"_q,
			bool(user->flags() & UserDataFlag::MutualContact));
		list.push_back(entry);
	}
	auto result = ToolOutcome();
	result.value.insert(u"total"_q, total);
	result.value.insert(u"offset"_q, offset);
	result.value.insert(u"friends"_q, list);
	return result;
}

void ListFriends(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	if (session->data().contactsLoaded().current()) {
		done(FriendsOf(session, arguments));
		return;
	}
	// Contacts come from the server once per launch; asked for now.
	struct Wait {
		ToolDone done;
		rpl::lifetime lifetime;
	};
	const auto wait = std::make_shared<Wait>();
	wait->done = std::move(done);
	const auto finish = [=](bool loaded) {
		if (const auto done = base::take(wait->done)) {
			done(loaded
				? FriendsOf(session, arguments)
				: Failed("The contacts did not load in time. Try again."));
		}
	};
	// The subscription holds the state weakly: the timeout below is what
	// keeps it alive, and what drops it when nothing came.
	const auto weak = std::weak_ptr<Wait>(wait);
	session->data().contactsLoaded().value(
	) | rpl::filter([](bool loaded) {
		return loaded;
	}) | rpl::take(1) | rpl::on_next([=] {
		if (const auto strong = weak.lock()) {
			if (const auto done = base::take(strong->done)) {
				done(FriendsOf(session, arguments));
			}
		}
	}, wait->lifetime);
	session->api().requestContacts();
	base::call_delayed(kContactsTimeout, session, [=] {
		finish(false);
	});
}

[[nodiscard]] QJsonObject UserJson(not_null<UserData*> user) {
	auto result = QJsonObject();
	result.insert(
		u"id"_q,
		QString::number(quint64(peerToUser(user->id).bare)));
	result.insert(u"name"_q, user->name());
	if (!user->username().isEmpty()) {
		result.insert(u"username"_q, user->username());
	}
	if (!user->phone().isEmpty()) {
		result.insert(u"phone"_q, user->phone());
	}
	result.insert(u"bot"_q, user->isBot());
	result.insert(u"friend"_q, user->isContact());
	return result;
}

// What Telegram said, in words an agent can act on.
[[nodiscard]] ToolOutcome ServerError(const MTP::Error &error) {
	const auto type = error.type();
	auto result = ToolOutcome();
	result.error = type.startsWith(u"FLOOD_WAIT_"_q)
		? (u"Telegram asks this account to wait "_q
			+ type.mid(11)
			+ u" seconds (FLOOD_WAIT). Do not retry sooner."_q)
		: (type == u"USERNAME_NOT_OCCUPIED"_q
			|| type == u"USERNAME_INVALID"_q)
		? u"No user has this username."_q
		: (type == u"PHONE_NOT_OCCUPIED"_q)
		? u"No user can be found by this phone number from this account."_q
		: (u"Telegram refused: "_q + type);
	return result;
}

// The user a friends tool names: by id among those the account has seen,
// by username or phone from the server.
void ResolveUser(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		Fn<void(UserData *user, ToolOutcome failure)> done) {
	const auto owner = &session->data();
	const auto resolved = [=](const MTPcontacts_ResolvedPeer &result) {
		const auto &data = result.data();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		const auto peerId = peerFromMTP(data.vpeer());
		const auto peer = peerId ? owner->peerLoaded(peerId) : nullptr;
		const auto user = peer ? peer->asUser() : nullptr;
		if (!user) {
			done(nullptr, Failed("This is not a user."));
		} else {
			done(user, ToolOutcome());
		}
	};
	const auto failed = [=](const MTP::Error &error) {
		done(nullptr, ServerError(error));
	};
	const auto id = arguments.value(u"user_id"_q).toString();
	const auto username = arguments.value(u"username"_q).toString();
	const auto phone = arguments.value(u"phone"_q).toString();
	if (!id.isEmpty()) {
		const auto user = owner->userLoaded(UserId(id.toULongLong()));
		if (!user) {
			done(nullptr, Failed(
				"This account has not seen a user with this id. Use the "
				"username or the phone instead."));
		} else {
			done(user, ToolOutcome());
		}
	} else if (!username.isEmpty()) {
		const auto known = owner->peerByUsername(username);
		if (const auto user = known ? known->asUser() : nullptr) {
			done(user, ToolOutcome());
			return;
		}
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(username),
			MTP_string()
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			resolved(result);
		}).fail([=](const MTP::Error &error) {
			failed(error);
		}).handleFloodErrors().send();
	} else {
		session->api().request(MTPcontacts_ResolvePhone(
			MTP_string(phone)
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			resolved(result);
		}).fail([=](const MTP::Error &error) {
			failed(error);
		}).handleFloodErrors().send();
	}
}

void FindUser(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveUser(session, arguments, [=](UserData *user, ToolOutcome failure) {
		if (!user) {
			done(std::move(failure));
			return;
		}
		auto result = ToolOutcome();
		result.value.insert(u"user"_q, UserJson(user));
		done(std::move(result));
	});
}

// Skill "friends_manage".
void AddFriend(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveUser(session, arguments, [=](UserData *user, ToolOutcome failure) {
		if (!user) {
			done(std::move(failure));
			return;
		} else if (user->isSelf()) {
			done(Failed("This is the account itself."));
			return;
		} else if (user->isContact()) {
			auto result = ToolOutcome();
			result.value.insert(u"added"_q, false);
			result.value.insert(u"already_friend"_q, true);
			result.value.insert(u"user"_q, UserJson(user));
			done(std::move(result));
			return;
		}
		const auto given = arguments.value(u"first_name"_q).toString();
		const auto first = !given.isEmpty()
			? given
			: !user->firstName.isEmpty()
			? user->firstName
			: user->name();
		const auto last = arguments.contains(u"last_name"_q)
			? arguments.value(u"last_name"_q).toString()
			: user->lastName;
		session->api().request(MTPcontacts_AddContact(
			MTP_flags(0),
			user->inputUser(),
			MTP_string(first),
			MTP_string(last),
			MTP_string(user->phone()),
			MTPTextWithEntities()
		)).done([=](const MTPUpdates &updates) {
			session->api().applyUpdates(updates);
			auto result = ToolOutcome();
			result.value.insert(u"added"_q, true);
			result.value.insert(u"already_friend"_q, false);
			result.value.insert(u"user"_q, UserJson(user));
			done(std::move(result));
		}).fail([=](const MTP::Error &error) {
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

void RemoveFriend(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveUser(session, arguments, [=](UserData *user, ToolOutcome failure) {
		if (!user) {
			done(std::move(failure));
			return;
		} else if (!user->isContact()) {
			auto result = ToolOutcome();
			result.value.insert(u"removed"_q, false);
			result.value.insert(u"was_friend"_q, false);
			result.value.insert(u"user"_q, UserJson(user));
			done(std::move(result));
			return;
		}
		session->api().request(MTPcontacts_DeleteContacts(
			MTP_vector<MTPInputUser>(1, user->inputUser())
		)).done([=](const MTPUpdates &updates) {
			session->api().applyUpdates(updates);
			auto result = ToolOutcome();
			result.value.insert(u"removed"_q, true);
			result.value.insert(u"was_friend"_q, true);
			result.value.insert(u"user"_q, UserJson(user));
			done(std::move(result));
		}).fail([=](const MTP::Error &error) {
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

// The chat a messages tool names: by the id list_chats gave, or by username.
void ResolveChat(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		Fn<void(PeerData *peer, ToolOutcome failure)> done) {
	const auto owner = &session->data();
	const auto id = arguments.value(u"chat_id"_q).toString();
	const auto username = arguments.value(u"chat_username"_q).toString();
	if (!id.isEmpty()) {
		const auto value = id.toULongLong();
		// list_chats gives the full peer id; a bare user id works too.
		auto peer = owner->peerLoaded(PeerId(PeerIdHelper(value)));
		if (!peer) {
			peer = owner->userLoaded(UserId(value));
		}
		if (!peer) {
			done(nullptr, Failed(
				"This account has no chat with this id. Take the id from "
				"list_chats, or give a username."));
		} else {
			done(peer, ToolOutcome());
		}
		return;
	}
	if (const auto known = owner->peerByUsername(username)) {
		done(known, ToolOutcome());
		return;
	}
	session->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(username),
		MTP_string()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		const auto &data = result.data();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		const auto peerId = peerFromMTP(data.vpeer());
		const auto peer = peerId ? owner->peerLoaded(peerId) : nullptr;
		if (!peer) {
			done(nullptr, Failed("Nothing has this username."));
		} else {
			done(peer, ToolOutcome());
		}
	}).fail([=](const MTP::Error &error) {
		done(nullptr, ServerError(error));
	}).handleFloodErrors().send();
}

[[nodiscard]] QString MediaKind(const MTPMessageMedia &media) {
	switch (media.type()) {
	case mtpc_messageMediaEmpty: return QString();
	case mtpc_messageMediaPhoto: return u"photo"_q;
	case mtpc_messageMediaDocument: return u"file"_q;
	case mtpc_messageMediaWebPage: return u"link_preview"_q;
	case mtpc_messageMediaGeo:
	case mtpc_messageMediaGeoLive:
	case mtpc_messageMediaVenue: return u"location"_q;
	case mtpc_messageMediaContact: return u"contact"_q;
	case mtpc_messageMediaPoll: return u"poll"_q;
	}
	return u"other"_q;
}

// Skill "messages". Asked from the server and read from the answer: the
// chat in the app is not touched, nothing is marked as read.
void GetMessages(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	const auto limit = arguments.value(u"limit"_q).toInt();
	const auto before = arguments.value(u"before_id"_q).toInt();
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		if (!peer) {
			done(std::move(failure));
			return;
		}
		const auto owner = &session->data();
		const auto self = session->userPeerId();
		const auto chatId = peer->id;
		const auto parse = [=](const QVector<MTPMessage> &list) {
			auto messages = QJsonArray();
			for (const auto &message : list) {
				auto entry = QJsonObject();
				auto from = PeerId();
				message.match([&](const MTPDmessage &data) {
					entry.insert(u"id"_q, data.vid().v);
					entry.insert(u"date"_q, data.vdate().v);
					entry.insert(u"out"_q, data.is_out());
					entry.insert(u"text"_q, qs(data.vmessage()));
					if (const auto media = data.vmedia()) {
						const auto kind = MediaKind(*media);
						if (!kind.isEmpty()) {
							entry.insert(u"attachment"_q, kind);
						}
					}
					if (const auto reply = data.vreply_to()) {
						reply->match([&](const MTPDmessageReplyHeader &d) {
							if (const auto id = d.vreply_to_msg_id()) {
								entry.insert(u"reply_to"_q, id->v);
							}
						}, [](const auto &) {
						});
					}
					from = data.vfrom_id()
						? peerFromMTP(*data.vfrom_id())
						: data.is_out()
						? self
						: chatId;
				}, [&](const MTPDmessageService &data) {
					entry.insert(u"id"_q, data.vid().v);
					entry.insert(u"date"_q, data.vdate().v);
					entry.insert(u"out"_q, data.is_out());
					entry.insert(u"service"_q, true);
					from = data.vfrom_id()
						? peerFromMTP(*data.vfrom_id())
						: chatId;
				}, [](const MTPDmessageEmpty &) {
				});
				if (entry.isEmpty()) {
					continue;
				}
				if (from) {
					entry.insert(
						u"from_id"_q,
						QString::number(quint64(from.value)));
					if (const auto sender = owner->peerLoaded(from)) {
						entry.insert(u"from_name"_q, sender->name());
					}
				}
				messages.push_back(entry);
			}
			auto result = ToolOutcome();
			result.value.insert(
				u"chat_id"_q,
				QString::number(quint64(chatId.value)));
			result.value.insert(u"chat_name"_q, peer->name());
			result.value.insert(u"messages"_q, messages);
			done(std::move(result));
		};
		session->api().request(MTPmessages_GetHistory(
			peer->input(),
			MTP_int(before),
			MTP_int(0),
			MTP_int(0),
			MTP_int(limit),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)
		)).done([=](const MTPmessages_Messages &result) {
			result.match([&](const MTPDmessages_messagesNotModified &) {
				parse(QVector<MTPMessage>());
			}, [&](const auto &data) {
				owner->processUsers(data.vusers());
				owner->processChats(data.vchats());
				parse(data.vmessages().v);
			});
		}).fail([=](const MTP::Error &error) {
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

// Skill "messages_send": the app's own sending, one plain text message.
void SendMessage(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	const auto text = arguments.value(u"text"_q).toString();
	const auto reply = arguments.value(u"reply_to"_q).toInt();
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		if (!peer) {
			done(std::move(failure));
			return;
		} else if (!Data::CanSendTexts(peer)) {
			done(Failed("This account can't write in this chat."));
			return;
		}
		const auto history = session->data().history(peer);
		auto message = Api::MessageToSend(Api::SendAction(history));
		message.textWithTags = { text, TextWithTags::Tags() };
		message.action.clearDraft = false; // The user's draft stays.
		if (reply > 0) {
			message.action.replyTo.messageId = FullMsgId(
				peer->id,
				MsgId(reply));
		}
		session->api().sendMessage(std::move(message));
		auto result = ToolOutcome();
		// Handed to the app's send queue: it is delivered, or shown as
		// failed in the chat, like a message typed by hand.
		result.value.insert(u"queued"_q, true);
		result.value.insert(
			u"chat_id"_q,
			QString::number(quint64(peer->id.value)));
		result.value.insert(u"chat_name"_q, peer->name());
		done(std::move(result));
	});
}

[[nodiscard]] QJsonObject ChatJson(not_null<PeerData*> peer) {
	auto result = QJsonObject();
	result.insert(u"chat_id"_q, QString::number(quint64(peer->id.value)));
	result.insert(u"chat_name"_q, peer->name());
	return result;
}

// Skill "chats_manage".
void MarkChatRead(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		if (!peer) {
			done(std::move(failure));
			return;
		}
		const auto history = session->data().historyLoaded(peer);
		if (!history) {
			done(Failed("This account has no chat with it yet."));
			return;
		}
		const auto was = history->unreadCount();
		session->data().histories().readInbox(history);
		auto result = ToolOutcome();
		result.value = ChatJson(peer);
		result.value.insert(u"was_unread"_q, was);
		done(std::move(result));
	});
}

// Skill "search".
// A group or channel as it is known without asking for its full info.
[[nodiscard]] QJsonObject ChatInfoJson(not_null<PeerData*> peer) {
	auto result = ChatJson(peer);
	result.insert(u"type"_q, peer->isBroadcast()
		? u"channel"_q
		: peer->isMegagroup()
		? u"supergroup"_q
		: u"group"_q);
	if (!peer->username().isEmpty()) {
		result.insert(u"username"_q, peer->username());
	}
	if (const auto channel = peer->asChannel()) {
		if (channel->membersCountKnown()) {
			result.insert(u"members"_q, channel->membersCount());
		}
		result.insert(u"member"_q, channel->amIn());
	} else if (const auto chat = peer->asChat()) {
		result.insert(u"members"_q, chat->count);
		result.insert(u"member"_q, chat->amIn());
	}
	if (peer->isVerified()) {
		result.insert(u"verified"_q, true);
	}
	if (peer->isScam() || peer->isFake()) {
		result.insert(u"scam"_q, true);
	}
	return result;
}

// Telegram's global search, groups and channels only.
void SearchChats(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	const auto query = arguments.value(u"query"_q).toString();
	const auto limit = arguments.value(u"limit"_q).toInt();
	const auto owner = &session->data();
	session->api().request(MTPcontacts_Search(
		MTP_flags(0),
		MTP_string(query),
		MTP_int(limit)
	)).done([=](const MTPcontacts_Found &result) {
		const auto &data = result.data();
		owner->processUsers(data.vusers());
		owner->processChats(data.vchats());
		auto list = QJsonArray();
		auto seen = std::vector<PeerId>();
		const auto add = [&](const QVector<MTPPeer> &peers) {
			for (const auto &entry : peers) {
				const auto peerId = peerFromMTP(entry);
				const auto peer = owner->peerLoaded(peerId);
				if (!peer
					|| peer->isUser()
					|| int(list.size()) >= limit
					|| ranges::contains(seen, peerId)) {
					continue;
				}
				seen.push_back(peerId);
				list.push_back(ChatInfoJson(peer));
			}
		};
		add(data.vmy_results().v); // Those the account is in come first.
		add(data.vresults().v);
		auto outcome = ToolOutcome();
		outcome.value.insert(u"query"_q, query);
		outcome.value.insert(u"chats"_q, list);
		done(std::move(outcome));
	}).fail([=](const MTP::Error &error) {
		done(ServerError(error));
	}).handleFloodErrors().send();
}

// What an invite link leads to. Looked at, not used: nobody joins.
void InviteInfo(
		not_null<Main::Session*> session,
		const QString &hash,
		ToolDone done) {
	const auto owner = &session->data();
	session->api().request(MTPmessages_CheckChatInvite(
		MTP_string(hash)
	)).done([=](const MTPChatInvite &result) {
		auto outcome = ToolOutcome();
		result.match([&](const MTPDchatInvite &data) {
			outcome.value.insert(u"chat_name"_q, qs(data.vtitle()));
			outcome.value.insert(u"type"_q, data.is_broadcast()
				? u"channel"_q
				: (data.is_channel() || data.is_megagroup())
				? u"supergroup"_q
				: u"group"_q);
			if (const auto about = data.vabout()) {
				outcome.value.insert(u"about"_q, qs(*about));
			}
			outcome.value.insert(
				u"members"_q,
				data.vparticipants_count().v);
			outcome.value.insert(u"member"_q, false);
			outcome.value.insert(u"public"_q, data.is_public());
			outcome.value.insert(
				u"request_needed"_q,
				data.is_request_needed());
			if (data.is_verified()) {
				outcome.value.insert(u"verified"_q, true);
			}
			if (data.is_scam() || data.is_fake()) {
				outcome.value.insert(u"scam"_q, true);
			}
		}, [&](const MTPDchatInviteAlready &data) {
			outcome.value = ChatInfoJson(owner->processChat(data.vchat()));
		}, [&](const MTPDchatInvitePeek &data) {
			outcome.value = ChatInfoJson(owner->processChat(data.vchat()));
		});
		done(std::move(outcome));
	}).fail([=](const MTP::Error &error) {
		const auto &type = error.type();
		if (type == u"INVITE_HASH_EXPIRED"_q
			|| type == u"INVITE_HASH_INVALID"_q
			|| type == u"INVITE_HASH_EMPTY"_q) {
			done(Failed("This invite link is not valid any more."));
		} else {
			done(ServerError(error));
		}
	}).handleFloodErrors().send();
}

void GetChatInfo(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	const auto invite = arguments.value(u"chat_invite"_q).toString();
	if (!invite.isEmpty()) {
		InviteInfo(session, invite, std::move(done));
		return;
	}
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		const auto channel = peer ? peer->asChannel() : nullptr;
		const auto chat = peer ? peer->asChat() : nullptr;
		if (!peer) {
			done(std::move(failure));
			return;
		} else if (!channel && !chat) {
			done(Failed("This is a person or a bot, not a group or channel."));
			return;
		}
		const auto owner = &session->data();
		const auto finish = [=](const MTPmessages_ChatFull &result) {
			const auto &data = result.data();
			owner->processUsers(data.vusers());
			owner->processChats(data.vchats());
			auto outcome = ToolOutcome();
			outcome.value = ChatInfoJson(peer);
			data.vfull_chat().match([&](const MTPDchannelFull &full) {
				outcome.value.insert(u"about"_q, qs(full.vabout()));
				if (const auto count = full.vparticipants_count()) {
					outcome.value.insert(u"members"_q, count->v);
				}
				if (const auto online = full.vonline_count()) {
					outcome.value.insert(u"online"_q, online->v);
				}
			}, [&](const MTPDchatFull &full) {
				outcome.value.insert(u"about"_q, qs(full.vabout()));
			}, [](const auto &) {
			});
			done(std::move(outcome));
		};
		const auto failed = [=](const MTP::Error &error) {
			done(ServerError(error));
		};
		if (channel) {
			session->api().request(MTPchannels_GetFullChannel(
				channel->inputChannel()
			)).done(finish).fail(failed).handleFloodErrors().send();
		} else {
			session->api().request(MTPmessages_GetFullChat(
				chat->inputChat()
			)).done(finish).fail(failed).handleFloodErrors().send();
		}
	});
}

// Skill "groups".
// A private group or channel, by the hash of its invite link.
void JoinByInvite(
		not_null<Main::Session*> session,
		const QString &hash,
		ToolDone done) {
	session->api().request(MTPmessages_ImportChatInvite(
		MTP_string(hash)
	)).done([=](const MTPmessages_ChatInviteJoinResult &result) {
		result.match([&](const MTPDmessages_chatInviteJoinResultOk &data) {
			session->api().applyUpdates(data.vupdates());
			auto outcome = ToolOutcome();
			const auto chats = data.vupdates().match([](
					const MTPDupdates &data) {
				return &data.vchats().v;
			}, [](const MTPDupdatesCombined &data) {
				return &data.vchats().v;
			}, [](const auto &) {
				return (const QVector<MTPChat>*)nullptr;
			});
			if (chats && !chats->isEmpty()) {
				const auto peerId = chats->front().match([](
						const MTPDchat &data) {
					return PeerId(ChatId(data.vid()));
				}, [](const MTPDchannel &data) {
					return PeerId(ChannelId(data.vid()));
				}, [](const auto &) {
					return PeerId(0);
				});
				if (const auto peer = session->data().peerLoaded(peerId)) {
					outcome.value = ChatJson(peer);
				}
			}
			outcome.value.insert(u"joined"_q, true);
			outcome.value.insert(u"already_member"_q, false);
			done(std::move(outcome));
		}, [&](const auto &) {
			done(Failed(
				"This group asks new members a question first. A "
				"person has to join it in the app."));
		});
	}).fail([=](const MTP::Error &error) {
		const auto &type = error.type();
		if (type == u"USER_ALREADY_PARTICIPANT"_q) {
			auto outcome = ToolOutcome();
			outcome.value.insert(u"joined"_q, false);
			outcome.value.insert(u"already_member"_q, true);
			done(std::move(outcome));
		} else if (type == u"INVITE_REQUEST_SENT"_q) {
			// The group approves new members by hand: asked, not in yet.
			auto outcome = ToolOutcome();
			outcome.value.insert(u"joined"_q, false);
			outcome.value.insert(u"already_member"_q, false);
			outcome.value.insert(u"requested"_q, true);
			done(std::move(outcome));
		} else if (type == u"INVITE_HASH_EXPIRED"_q
			|| type == u"INVITE_HASH_INVALID"_q
			|| type == u"INVITE_HASH_EMPTY"_q) {
			done(Failed("This invite link is not valid any more."));
		} else {
			done(ServerError(error));
		}
	}).handleFloodErrors().send();
}

// "Joining" a bot: /start, through the app's normal sending.
void StartBot(
		not_null<Main::Session*> session,
		not_null<UserData*> bot,
		ToolDone done) {
	const auto history = session->data().history(bot);
	auto message = Api::MessageToSend(Api::SendAction(history));
	message.textWithTags = { u"/start"_q, TextWithTags::Tags() };
	message.action.clearDraft = false; // The user's draft stays.
	session->api().sendMessage(std::move(message));
	auto outcome = ToolOutcome();
	outcome.value = ChatJson(bot);
	outcome.value.insert(u"started"_q, true);
	outcome.value.insert(u"joined"_q, false);
	outcome.value.insert(u"already_member"_q, false);
	done(std::move(outcome));
}

void JoinChat(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	const auto invite = arguments.value(u"chat_invite"_q).toString();
	if (!invite.isEmpty()) {
		JoinByInvite(session, invite, std::move(done));
		return;
	}
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		const auto channel = peer ? peer->asChannel() : nullptr;
		const auto user = peer ? peer->asUser() : nullptr;
		if (!peer) {
			done(std::move(failure));
			return;
		} else if (user && user->isBot()) {
			StartBot(session, user, done);
			return;
		} else if (!channel) {
			done(Failed(
				"This is a person, not a group, channel or bot. Use "
				"add_friend or send_message."));
			return;
		} else if (channel->amIn()) {
			auto result = ToolOutcome();
			result.value = ChatJson(peer);
			result.value.insert(u"joined"_q, false);
			result.value.insert(u"already_member"_q, true);
			done(std::move(result));
			return;
		}
		session->api().request(MTPchannels_JoinChannel(
			channel->inputChannel()
		)).done([=](const MTPmessages_ChatInviteJoinResult &result) {
			result.match([&](const MTPDmessages_chatInviteJoinResultOk &data) {
				session->api().applyUpdates(data.vupdates());
				auto outcome = ToolOutcome();
				outcome.value = ChatJson(peer);
				outcome.value.insert(u"joined"_q, true);
				outcome.value.insert(u"already_member"_q, false);
				done(std::move(outcome));
			}, [&](const auto &) {
				done(Failed(
					"This group asks new members a question first. A "
					"person has to join it in the app."));
			});
		}).fail([=](const MTP::Error &error) {
			if (error.type() == u"INVITE_REQUEST_SENT"_q) {
				auto outcome = ToolOutcome();
				outcome.value = ChatJson(peer);
				outcome.value.insert(u"joined"_q, false);
				outcome.value.insert(u"already_member"_q, false);
				outcome.value.insert(u"requested"_q, true);
				done(std::move(outcome));
				return;
			}
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

void LeaveChat(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		const auto channel = peer ? peer->asChannel() : nullptr;
		if (!peer) {
			done(std::move(failure));
			return;
		} else if (!channel) {
			done(Failed("Only supergroups and channels can be left here."));
			return;
		} else if (channel->amCreator()) {
			done(Failed(
				"The account owns this chat. Leaving it is done by hand "
				"in the app."));
			return;
		} else if (!channel->amIn()) {
			auto result = ToolOutcome();
			result.value = ChatJson(peer);
			result.value.insert(u"left"_q, false);
			result.value.insert(u"was_member"_q, false);
			done(std::move(result));
			return;
		}
		session->api().request(MTPchannels_LeaveChannel(
			channel->inputChannel()
		)).done([=](const MTPUpdates &updates) {
			session->api().applyUpdates(updates);
			auto result = ToolOutcome();
			result.value = ChatJson(peer);
			result.value.insert(u"left"_q, true);
			result.value.insert(u"was_member"_q, true);
			done(std::move(result));
		}).fail([=](const MTP::Error &error) {
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

// Skill "groups_manage".
void CreateGroup(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	session->api().request(MTPchannels_CreateChannel(
		MTP_flags(MTPchannels_CreateChannel::Flag::f_megagroup),
		MTP_string(arguments.value(u"title"_q).toString()),
		MTP_string(arguments.value(u"about"_q).toString()),
		MTPInputGeoPoint(), // geo_point
		MTPstring(), // address
		MTPint() // ttl_period
	)).done([=](const MTPUpdates &updates) {
		const auto chats = updates.match([](const MTPDupdates &data) {
			return &data.vchats().v;
		}, [](const MTPDupdatesCombined &data) {
			return &data.vchats().v;
		}, [](const auto &) {
			return (const QVector<MTPChat>*)nullptr;
		});
		// The updates themselves may wait for a gap to be filled: the group
		// is known right away only if it is added here.
		if (chats) {
			session->data().processChats(MTP_vector<MTPChat>(*chats));
		}
		session->api().applyUpdates(updates);
		const auto created = (chats
			&& !chats->isEmpty()
			&& chats->front().type() == mtpc_channel)
			? session->data().channelLoaded(
				ChannelId(chats->front().c_channel().vid()))
			: nullptr;
		if (!created) {
			// Made, but not told which one it is: not a reason to retry.
			done(Failed(
				"The group was created, but Telegram did not say its id. "
				"Find it with list_chats, do not create it again."));
			return;
		}
		auto outcome = ToolOutcome();
		outcome.value = ChatJson(created);
		outcome.value.insert(u"created"_q, true);
		done(std::move(outcome));
	}).fail([=](const MTP::Error &error) {
		done(ServerError(error));
	}).handleFloodErrors().send();
}

void AddGroupMemberTo(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		not_null<UserData*> user,
		ToolDone done) {
	const auto finish = [=](bool added) {
		auto outcome = ToolOutcome();
		outcome.value = ChatJson(peer);
		outcome.value.insert(u"added"_q, added);
		outcome.value.insert(u"already_member"_q, !added);
		outcome.value.insert(u"user"_q, UserJson(user));
		done(std::move(outcome));
	};
	const auto invited = [=](const MTPmessages_InvitedUsers &result) {
		const auto &data = result.data();
		session->api().applyUpdates(data.vupdates());
		if (!data.vmissing_invitees().v.isEmpty()) {
			done(Failed(
				"This user's privacy settings do not let the account add "
				"them. Do not retry; they can join by an invite link."));
			return;
		}
		finish(true);
	};
	const auto failed = [=](const MTP::Error &error) {
		if (error.type() == u"USER_ALREADY_PARTICIPANT"_q) {
			finish(false);
		} else {
			done(ServerError(error));
		}
	};
	if (const auto chat = peer->asChat()) {
		session->api().request(MTPmessages_AddChatUser(
			chat->inputChat(),
			user->inputUser(),
			MTP_int(0) // Earlier messages are not forwarded.
		)).done(invited).fail(failed).handleFloodErrors().send();
	} else if (const auto channel = peer->asChannel()) {
		session->api().request(MTPchannels_InviteToChannel(
			channel->inputChannel(),
			MTP_vector<MTPInputUser>(1, user->inputUser())
		)).done(invited).fail(failed).handleFloodErrors().send();
	} else {
		done(Failed("This is not a group."));
	}
}

void AddGroupMember(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		if (!peer) {
			done(std::move(failure));
			return;
		}
		const auto chat = peer->asChat();
		const auto channel = peer->asChannel();
		if (!chat && !(channel && channel->isMegagroup())) {
			done(Failed("This is not a group."));
			return;
		} else if (chat && chat->isDeactivated()) {
			done(Failed(
				"This group is closed or became a supergroup. Take the new "
				"id from list_chats."));
			return;
		} else if (chat ? !chat->canAddMembers() : !channel->canAddMembers()) {
			done(Failed("The account may not add members to this group."));
			return;
		}
		ResolveUser(session, arguments, [=](
				UserData *user,
				ToolOutcome failure) {
			if (!user) {
				done(std::move(failure));
			} else if (user->isSelf()) {
				done(Failed("This is the account itself."));
			} else if (!user->isBot() && !user->isContact()) {
				// Pulling strangers into groups is what gets accounts
				// restricted.
				done(Failed(
					"Only bots and friends of the account can be added. "
					"Others can join by an invite link."));
			} else if (user->isBot() && user->botInfo->cantJoinGroups) {
				done(Failed("This bot does not join groups."));
			} else {
				AddGroupMemberTo(session, peer, user, done);
			}
		});
	});
}

void GetInviteLink(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	ResolveChat(session, arguments, [=](PeerData *peer, ToolOutcome failure) {
		if (!peer) {
			done(std::move(failure));
			return;
		}
		const auto chat = peer->asChat();
		const auto channel = peer->asChannel();
		if (!chat && !(channel && channel->isMegagroup())) {
			done(Failed("This is not a group."));
			return;
		} else if (chat && chat->isDeactivated()) {
			done(Failed(
				"This group is closed or became a supergroup. Take the new "
				"id from list_chats."));
			return;
		} else if (chat
			? !chat->canHaveInviteLink()
			: !channel->canHaveInviteLink()) {
			done(Failed(
				"The account may not invite people to this group by link."));
			return;
		}
		const auto finish = [=](const QString &link, bool created) {
			auto outcome = ToolOutcome();
			outcome.value = ChatJson(peer);
			outcome.value.insert(u"link"_q, link);
			outcome.value.insert(u"created"_q, created);
			done(std::move(outcome));
		};
		const auto known = chat ? chat->inviteLink() : channel->inviteLink();
		if (!known.isEmpty()) {
			finish(known, false);
			return;
		}
		session->api().request(MTPmessages_ExportChatInvite(
			MTP_flags(0),
			peer->input(),
			MTPint(), // expire_date
			MTPint(), // usage_limit
			MTPstring(), // title
			MTPStarsSubscriptionPricing()
		)).done([=](const MTPExportedChatInvite &result) {
			result.match([&](const MTPDchatInviteExported &data) {
				finish(qs(data.vlink()), true);
			}, [&](const MTPDchatInvitePublicJoinRequests &) {
				done(Failed("Telegram did not make an invite link."));
			});
		}).fail([=](const MTP::Error &error) {
			done(ServerError(error));
		}).handleFloodErrors().send();
	});
}

// Skill "profile".
void UpdateProfile(
		not_null<Main::Session*> session,
		const QJsonObject &arguments,
		ToolDone done) {
	using Flag = MTPaccount_UpdateProfile::Flag;
	const auto first = arguments.contains(u"first_name"_q);
	const auto last = arguments.contains(u"last_name"_q);
	const auto bio = arguments.contains(u"bio"_q);
	const auto flags = (first ? Flag::f_first_name : Flag(0))
		| (last ? Flag::f_last_name : Flag(0))
		| (bio ? Flag::f_about : Flag(0));
	session->api().request(MTPaccount_UpdateProfile(
		MTP_flags(flags),
		MTP_string(arguments.value(u"first_name"_q).toString()),
		MTP_string(arguments.value(u"last_name"_q).toString()),
		MTP_string(arguments.value(u"bio"_q).toString())
	)).done([=](const MTPUser &result) {
		const auto user = session->data().processUser(result);
		if (bio) {
			user->setAbout(arguments.value(u"bio"_q).toString());
		}
		auto outcome = ToolOutcome();
		outcome.value.insert(u"updated"_q, true);
		outcome.value.insert(u"name"_q, user->name());
		if (bio) {
			outcome.value.insert(
				u"bio"_q,
				arguments.value(u"bio"_q).toString());
		}
		done(std::move(outcome));
	}).fail([=](const MTP::Error &error) {
		done(ServerError(error));
	}).handleFloodErrors().send();
}

// Skill "proxy". The proxy setting belongs to the app, not to an account.
[[nodiscard]] QString ProxyTypeName(MTP::ProxyData::Type type) {
	using Type = MTP::ProxyData::Type;
	switch (type) {
	case Type::Socks5: return u"socks5"_q;
	case Type::Http: return u"http"_q;
	case Type::Mtproto: return u"mtproto"_q;
	case Type::Web: return u"web"_q;
	case Type::None: break;
	}
	return u"none"_q;
}

[[nodiscard]] QString ProxyModeName() {
	const auto &proxy = Core::App().settings().proxy();
	return proxy.isSystem()
		? u"system"_q
		: (proxy.isEnabled() && proxy.selected())
		? u"proxy"_q
		: u"direct"_q;
}

// Never the password / the secret.
[[nodiscard]] QJsonObject ProxyJson(
		const MTP::ProxyData &proxy,
		int index,
		bool selected) {
	using Type = MTP::ProxyData::Type;
	auto result = QJsonObject();
	result.insert(u"index"_q, index);
	result.insert(u"type"_q, ProxyTypeName(proxy.type));
	result.insert(u"host"_q, proxy.host);
	result.insert(u"port"_q, int(proxy.port));
	if (proxy.type == Type::Socks5 || proxy.type == Type::Http) {
		result.insert(u"user"_q, proxy.user);
		result.insert(u"has_password"_q, !proxy.password.isEmpty());
	}
	result.insert(u"selected"_q, selected);
	return result;
}

[[nodiscard]] ToolOutcome ProxiesOutcome() {
	const auto &proxy = Core::App().settings().proxy();
	const auto mode = ProxyModeName();
	const auto used = (mode == u"proxy"_q)
		? proxy.indexInList(proxy.selected())
		: -1;
	auto list = QJsonArray();
	auto index = 0;
	for (const auto &entry : proxy.list()) {
		list.push_back(ProxyJson(entry, index + 1, index == used));
		++index;
	}
	auto outcome = ToolOutcome();
	outcome.value.insert(u"mode"_q, mode);
	outcome.value.insert(u"proxies"_q, list);
	return outcome;
}

[[nodiscard]] ToolOutcome AddProxy(const QJsonObject &arguments) {
	using Type = MTP::ProxyData::Type;
	const auto type = arguments.value(u"type"_q).toString();
	auto data = MTP::ProxyData();
	data.type = (type == u"socks5"_q)
		? Type::Socks5
		: (type == u"http"_q)
		? Type::Http
		: Type::Mtproto;
	data.host = arguments.value(u"host"_q).toString();
	data.port = uint32(arguments.value(u"port"_q).toInt());
	data.user = arguments.value(u"user"_q).toString();
	data.password = arguments.value(u"password"_q).toString();
	if (!data.valid()) {
		return Failed((data.type == Type::Mtproto)
			? "This is not a usable mtproto proxy: check the secret."
			: "This is not a usable proxy.");
	}
	auto &proxy = Core::App().settings().proxy();
	const auto existed = (proxy.indexInList(data) >= 0);
	if (!existed) {
		proxy.addToList(data);
	}
	const auto use = arguments.value(u"use"_q).toBool(true);
	if (use) {
		Core::App().setCurrentProxy(
			data,
			MTP::ProxyData::Settings::Enabled);
	}
	Local::writeSettings();
	auto outcome = ProxiesOutcome();
	outcome.value.insert(u"added"_q, !existed);
	outcome.value.insert(u"index"_q, proxy.indexInList(data) + 1);
	outcome.value.insert(u"used"_q, use);
	return outcome;
}

[[nodiscard]] ToolOutcome UseProxy(const QJsonObject &arguments) {
	using Mode = MTP::ProxyData::Settings;
	auto &proxy = Core::App().settings().proxy();
	if (arguments.contains(u"mode"_q)) {
		const auto system
			= (arguments.value(u"mode"_q).toString() == u"system"_q);
		Core::App().setCurrentProxy(
			proxy.selected(),
			system ? Mode::System : Mode::Disabled);
	} else {
		const auto index = arguments.value(u"index"_q).toInt();
		if (index < 1 || index > int(proxy.list().size())) {
			return Failed(
				"No proxy has this index. Call list_proxies to see them.");
		}
		const auto data = proxy.list()[index - 1];
		if (!data.valid()) {
			return Failed("This saved proxy is not usable.");
		}
		Core::App().setCurrentProxy(data, Mode::Enabled);
	}
	Local::writeSettings();
	return ProxiesOutcome();
}

[[nodiscard]] ToolOutcome RemoveProxy(const QJsonObject &arguments) {
	using Mode = MTP::ProxyData::Settings;
	auto &proxy = Core::App().settings().proxy();
	const auto index = arguments.value(u"index"_q).toInt();
	if (index < 1 || index > int(proxy.list().size())) {
		return Failed(
			"No proxy has this index. Call list_proxies to see them.");
	}
	const auto data = proxy.list()[index - 1];
	const auto selected = (proxy.selected() == data);
	const auto inUse = selected && proxy.isEnabled();
	if (!proxy.removeFromList(data)) {
		return Failed("This proxy could not be removed.");
	}
	if (selected) {
		// The one in use: a direct connection from now on.
		Core::App().setCurrentProxy(
			MTP::ProxyData(),
			inUse ? Mode::Disabled : proxy.settings());
	}
	Local::writeSettings();
	auto outcome = ProxiesOutcome();
	outcome.value.insert(u"removed"_q, true);
	return outcome;
}

// Skill "chats".
[[nodiscard]] ToolOutcome ChatsOf(
		not_null<Main::Session*> session,
		const QJsonObject &arguments) {
	const auto unreadOnly = arguments.value(u"unread_only"_q).toBool();
	const auto limit = arguments.value(u"limit"_q).toInt();
	const auto offset = arguments.value(u"offset"_q).toInt();
	const auto chats = session->data().chatsList();
	auto total = 0;
	auto list = QJsonArray();
	for (const auto &row : chats->indexed()->all()) {
		const auto history = row->history();
		if (!history) {
			continue; // The archive row.
		}
		const auto peer = history->peer;
		const auto unread = history->unreadCount();
		const auto marked = history->unreadMark();
		if (unreadOnly && !unread && !marked) {
			continue;
		}
		const auto index = total++;
		if (index < offset || int(list.size()) >= limit) {
			continue;
		}
		const auto user = peer->asUser();
		auto entry = QJsonObject();
		entry.insert(u"id"_q, QString::number(quint64(peer->id.value)));
		entry.insert(u"type"_q, user
			? (user->isBot() ? u"bot"_q : u"user"_q)
			: peer->isBroadcast()
			? u"channel"_q
			: peer->isMegagroup()
			? u"supergroup"_q
			: u"group"_q);
		entry.insert(u"name"_q, peer->name());
		if (!peer->username().isEmpty()) {
			entry.insert(u"username"_q, peer->username());
		}
		entry.insert(u"unread"_q, unread);
		entry.insert(u"unread_mark"_q, marked);
		entry.insert(
			u"muted"_q,
			session->data().notifySettings().isMuted(peer));
		entry.insert(u"pinned"_q, row->entry()->isPinnedDialog(FilterId()));
		if (const auto item = history->chatListMessage()) {
			entry.insert(u"last_message_date"_q, double(item->date()));
		}
		list.push_back(entry);
	}
	auto result = ToolOutcome();
	result.value.insert(u"total"_q, total);
	result.value.insert(u"offset"_q, offset);
	// False while the app has loaded only the top of a long chat list.
	result.value.insert(u"complete"_q, chats->loaded());
	result.value.insert(u"chats"_q, list);
	return result;
}

[[nodiscard]] Backend MakeBackend() {
	auto result = Backend();
	result.skillEnabled = [](quint64 account, const QString &skill) {
		return SkillEnabled(account, skill);
	};
	result.nowMs = [] {
		return QDateTime::currentMSecsSinceEpoch();
	};
	result.loadTimes = [](const QString &key) {
		return ParseTimes(Settings::GetString(key));
	};
	result.saveTimes = [](
			const QString &key,
			const std::vector<qint64> &times) {
		if (times.empty()) {
			Settings::Remove(key);
		} else {
			Settings::SetString(key, SerializeTimes(times));
		}
	};
	result.call = [](
			const QString &tool,
			quint64 account,
			const QJsonObject &arguments,
			ToolDone done) {
		const auto session = SessionOf(account);
		if (!session) {
			done(Failed(
				"No such account is logged in. Call list_accounts to see "
				"the accounts."));
		} else if (tool == u"list_proxies"_q) {
			done(ProxiesOutcome());
		} else if (tool == u"add_proxy"_q) {
			done(AddProxy(arguments));
		} else if (tool == u"use_proxy"_q) {
			done(UseProxy(arguments));
		} else if (tool == u"remove_proxy"_q) {
			done(RemoveProxy(arguments));
		} else if (tool == u"list_friends"_q) {
			ListFriends(session, arguments, std::move(done));
		} else if (tool == u"list_chats"_q) {
			done(ChatsOf(session, arguments));
		} else if (tool == u"get_messages"_q) {
			GetMessages(session, arguments, std::move(done));
		} else if (tool == u"send_message"_q) {
			SendMessage(session, arguments, std::move(done));
		} else if (tool == u"mark_chat_read"_q) {
			MarkChatRead(session, arguments, std::move(done));
		} else if (tool == u"search_chats"_q) {
			SearchChats(session, arguments, std::move(done));
		} else if (tool == u"get_chat_info"_q) {
			GetChatInfo(session, arguments, std::move(done));
		} else if (tool == u"join_chat"_q) {
			JoinChat(session, arguments, std::move(done));
		} else if (tool == u"leave_chat"_q) {
			LeaveChat(session, arguments, std::move(done));
		} else if (tool == u"create_group"_q) {
			CreateGroup(session, arguments, std::move(done));
		} else if (tool == u"add_group_member"_q) {
			AddGroupMember(session, arguments, std::move(done));
		} else if (tool == u"get_invite_link"_q) {
			GetInviteLink(session, arguments, std::move(done));
		} else if (tool == u"update_profile"_q) {
			UpdateProfile(session, arguments, std::move(done));
		} else if (tool.startsWith(u"botfather_"_q)) {
			RunBotFather(session, tool, arguments, std::move(done));
		} else if (tool == u"find_user"_q) {
			FindUser(session, arguments, std::move(done));
		} else if (tool == u"add_friend"_q) {
			AddFriend(session, arguments, std::move(done));
		} else if (tool == u"remove_friend"_q) {
			RemoveFriend(session, arguments, std::move(done));
		} else {
			done(Failed("This tool is not available."));
		}
	};
	result.locked = [] {
		return Core::App().passcodeLocked()
			|| !Core::App().domain().started();
	};
	result.accounts = [] {
		auto list = std::vector<AccountInfo>();
		const auto &domain = Core::App().domain();
		const auto active = &domain.active();
		for (const auto account : ShownAccounts()) {
			const auto session = &account->session();
			const auto user = session->user();
			auto info = AccountInfo();
			info.id = quint64(session->userId().bare);
			info.index = int(list.size()) + 1;
			info.name = user->name();
			info.username = user->username();
			info.phone = user->phone();
			info.unread = session->data().unreadBadge();
			info.unreadMuted = session->data().unreadBadgeMuted();
			info.premium = user->isPremium();
			info.active = (account.get() == active);
			list.push_back(std::move(info));
		}
		return list;
	};
	result.activate = [](quint64 id) {
		for (const auto account : ShownAccounts()) {
			if (quint64(account->session().userId().bare) == id) {
				// The switcher's own path: asks first when leaving the
				// current account would drop something (an ongoing call).
				Core::App().domain().maybeActivate(account);
				return QString();
			}
		}
		return QString::fromLatin1(
			"No such account is logged in. Call list_accounts to see the "
			"accounts.");
	};
	return result;
}

void Stop() {
	auto &state = State();
	if (!state.server && state.error.isEmpty()) {
		return;
	}
	state.server = nullptr;
	state.error = QString();
	state.changes.fire({});
}

void Listen() {
	auto &state = State();
	if (state.server) {
		return;
	}
	(void)Token(); // Created before the first request, not during it.
	auto server = std::make_unique<Server>(MakeBackend(), [] {
		return Token();
	});
	const auto wanted = int(Settings::GetInt(
		QString::fromLatin1(kPortSetting),
		kDefaultPort));
	const auto first = (wanted > 1023 && wanted < 65536 - kPortAttempts)
		? wanted
		: int(kDefaultPort);
	// A second copy of the app (another working folder) takes the next one.
	if (!server->listen(first, kPortAttempts)) {
		state.error = Tr(
			"端口被占用，无法启动",
			"Could not start: the ports are in use")
			+ u" ("_q
			+ QString::number(first)
			+ u"-"_q
			+ QString::number(first + kPortAttempts - 1)
			+ u")"_q;
		LOG(("Luckgram MCP Error: could not listen on 127.0.0.1:%1-%2: %3"
			).arg(first
			).arg(first + kPortAttempts - 1
			).arg(server->errorString()));
		state.changes.fire({});
		return;
	}
	state.error = QString();
	state.server = std::move(server);
	LOG(("Luckgram MCP: listening on 127.0.0.1:%1").arg(Port()));
	state.changes.fire({});
}

} // namespace

Backend AppBackend() {
	return MakeBackend();
}

void Start() {
	auto &state = State();
	if (state.started) {
		return;
	}
	state.started = true;
	Settings::EnabledValue(
		QString::fromLatin1(kFeatureKey)
	) | rpl::on_next([](bool enabled) {
		if (enabled) {
			Listen();
		} else {
			Stop();
		}
	}, state.lifetime);
	// The server holds sockets: gone before the application object is.
	QObject::connect(
		QCoreApplication::instance(),
		&QCoreApplication::aboutToQuit,
		[] {
			auto &state = State();
			state.lifetime.destroy();
			state.server = nullptr;
		});
	Cloud::Start();
}

bool Running() {
	const auto &state = State();
	return state.server && state.server->port();
}

int Port() {
	const auto &state = State();
	return state.server ? state.server->port() : 0;
}

QString LastError() {
	return State().error;
}

rpl::producer<> StateChanges() {
	return State().changes.events();
}

std::vector<AccountRow> AccountRows() {
	auto result = std::vector<AccountRow>();
	if (Core::App().passcodeLocked() || !Core::App().domain().started()) {
		return result;
	}
	for (const auto account : ShownAccounts()) {
		const auto session = &account->session();
		result.push_back({
			.id = quint64(session->userId().bare),
			.name = session->user()->name(),
		});
	}
	return result;
}

bool SkillEnabled(quint64 account, const QString &skill) {
	return Settings::GetBool(SkillSettingKey(skill, account), false);
}

void SetSkillEnabled(quint64 account, const QString &skill, bool enabled) {
	const auto key = SkillSettingKey(skill, account);
	if (enabled) {
		Settings::SetBool(key, true);
	} else {
		Settings::Remove(key); // Off is the default: no key left behind.
	}
	LOG(("Luckgram MCP: skill %1 %2 for account %3."
		).arg(skill
		).arg(enabled ? u"on"_q : u"off"_q
		).arg(account));
}

QString Token() {
	auto &state = State();
	if (!IsValidToken(state.token)) {
		state.token = SecureStore::Get(kTokenName);
	}
	if (!IsValidToken(state.token)) {
		state.token = NewToken();
		SecureStore::Set(kTokenName, state.token);
	}
	return state.token;
}

void RegenerateToken() {
	auto &state = State();
	state.token = NewToken();
	SecureStore::Set(kTokenName, state.token);
	LOG(("Luckgram MCP: access token regenerated."));
	state.changes.fire({});
}

} // namespace Luckgram::Mcp
