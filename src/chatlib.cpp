//
// YaPB, based on PODBot by Markus Klinge ("CountFloyd").
// Copyright © YaPB Project Developers <yapb@jeefo.net>.
//
// SPDX-License-Identifier: MIT
//

#include <yapb.h>
#include <tactical_comms.h>
#include <map_callouts.h>

ConVar cv_chat ("chat", "0", "Enables or disables bot chat functionality.");
ConVar cv_chat_percent ("chat_percent", "30", "Bot's chance to send random dead chat when killed.", true, 0.0f, 100.0f);

BotChatManager::BotChatManager () {
   m_clanTags = {
      { "[[", "]]" }, { "-=", "=-" }, { "-[", "]-" }, { "-]", "[-" },
      { "-}", "{-" }, { "-{", "}-" }, { "<[", "]>" }, { "<]", "[>" },
      { "[-", "-]" }, { "]-", "-[" }, { "{-", "-}" }, { "}-", "-{" },

      { "[", "]" }, { "{", "}" }, { "<", "[" }, { ">", "<" }, { ")", "(" },
      { "-", "-" }, { "|", "|" }, { "=", "=" }, { "+", "+" }, { "(", ")" },
   };
}

void BotChatManager::stripTags (String &line) {
   if (line.empty ()) {
      return;
   }

   for (const auto &tag : m_clanTags) {
      const size_t start = line.find (tag.first, 0);

      if (start != String::InvalidIndex) {
         const size_t end = line.find (tag.second, start);
         const size_t diff = end - start;

         if (end != String::InvalidIndex && end > start && diff < 32 && diff > 1) {
            line.erase (start, diff + tag.second.length ());
            continue;
         }
      }
   }
}

void BotChatManager::humanizePlayerName (String &playerName) {
   if (playerName.empty ()) {
      return;
   }

   // drop tag marks, 80 percent of time
   if (rg.chance (80)) {
      stripTags (playerName);
   }
   else {
      playerName.trim ();
   }

   // sometimes switch name to lower characters, only valid for the english languge
   if (rg.chance (8) && cv_language.as <StringRef> () == "en") {
      playerName.lowercase ();
   }
}

void BotChatManager::addChatErrors (String &line) {
   // sometimes switch name to lower characters, only valid for the english languge
   if (rg.chance (8) && cv_language.as <StringRef> () == "en") {
      line.lowercase ();
   }
   const auto length = static_cast <int32_t> (line.length ());

   if (length > 15) {
     const auto percentile = length / 2;
     // prevent garbled text in Chinese chat messages
      if (cv_language.as <StringRef>() == "chs" || cv_language.as <StringRef>() == "cht") {
         // "length / 2" percent of time drop a character
         if (rg.chance(percentile)) {
            for (int i = 0; i < 6; ++i) { // try several times
               auto pos = rg(length / 8, length - length / 8);
               auto c = static_cast<unsigned char>(line[pos]);
               if (c < 0x80 && isalnum(c)) { // apply for alphas and nums only
                  line.erase(static_cast <size_t>(pos));
                  break;
               }
            }
         }

         // "length" / 4 precent of time swap character
         if (rg.chance(percentile / 2)) {
            for (int i = 0; i < 6; ++i) { // try several times
               auto pos = static_cast <size_t>(rg(length / 8, 3 * length / 8)); // choose random position in string
               auto c1 = static_cast<unsigned char>(line[pos]);
               auto c2 = static_cast<unsigned char>(line[pos + 1]);
               if (c1 < 0x80 && c2 < 0x80 && isalnum(c1) && isalnum(c2)) {
                  cr::swap(line[pos], line[pos + 1]);
                  break;
               }
            }
         }
      }
      else {
         // "length / 2" percent of time drop a character
         if (rg.chance(percentile)) {
            auto pos = rg(length / 8, length - length / 8);
            line.erase(static_cast <size_t> (pos));
         }

         // "length" / 4 precent of time swap character
         if (rg.chance(percentile / 2)) {
            auto pos = static_cast <size_t> (rg(length / 8, 3 * length / 8)); // choose random position in string
            cr::swap(line[pos], line[pos + 1]);
         }
      }
   }
}

bool BotChatManager::checkKeywords (StringRef line, String &reply) {
   // this function checks is string contain keyword, and generates reply to it

   if (!cv_chat || line.empty ()) {
      return false;
   }

   for (auto &factory : conf.getReplies ()) {
      for (const auto &keyword : factory.keywords) {

         // check is keyword has occurred in message
         if (line.find (keyword) != String::InvalidIndex) {
            auto &usedReplies = factory.usedReplies;

            if (usedReplies.length () >= factory.replies.length () / 4) {
               usedReplies.clear ();
            }

            if (!factory.replies.empty ()) {
               bool replyUsed = false;
               StringRef choosenReply = factory.replies.random ();

               // don't say this twice
               for (auto &used : usedReplies) {
                  if (used.contains (choosenReply)) {
                     replyUsed = true;
                     break;
                  }
               }

               // reply not used, so use it
               if (!replyUsed) {
                  reply.assign (choosenReply); // update final buffer
                  usedReplies.push (choosenReply); // add to ignore list

                  return true;
               }
            }
         }
      }
   }
   // didn't find a keyword? 70% of the time use some universal reply
   if (rg.chance (70) && conf.hasChatBank (Chat::NoKeyword)) {
      reply.assign (conf.pickRandomFromChatBank (Chat::NoKeyword));
      return true;
   }
   return false;
}

void Bot::prepareChatMessage (StringRef message) {
   // this function parses messages from the botchat, replaces keywords and converts names into a more human style

   if (!cv_chat || message.empty ()) {
      return;
   }
   m_chatBuffer = message;

   // must be called before return or on the end
   auto addChatErrors = [&] () {
      if (!m_chatBuffer.empty ()) {
         chatlib.addChatErrors (m_chatBuffer);
      }
   };

   // need to check if we're have special symbols
   size_t pos = message.find ('%');

   // nothing found, bail out
   if (pos == String::InvalidIndex || pos >= message.length ()) {
      addChatErrors ();
      return;
   }

   // get the humanized name out of client
   auto humanizedName = [] (int index) -> String {
      auto ent = game.playerOfIndex (index);

      if (!game.isPlayerEntity (ent)) {
         return "unknown";
      }
      String playerName = ent->v.netname.chars ();
      chatlib.humanizePlayerName (playerName);

      return playerName;
   };

   // find highfrag player
   auto getHighfragPlayer = [&] () -> String {
      int highestFrags = -1;
      int index = 0;

      for (int i = 0; i < game.maxClients (); ++i) {
         const Client &client = util.getClient (i);

         if (!(client.flags & ClientFlags::Used) || client.ent == ent ()) {
            continue;
         }
         const auto frags = static_cast <int> (client.ent->v.frags);

         if (frags > highestFrags) {
            highestFrags = frags;
            index = i;
         }
      }
      return humanizedName (index);
   };

   // get roundtime
   auto getRoundTime = [] () -> String {
      const auto roundTimeSecs = static_cast <int> (gameState.getRoundEndTime () - game.time ());

      String roundTime {};
      roundTime.assignf ("%02d:%02d", cr::clamp (roundTimeSecs / 60, 0, 59), cr::clamp (cr::abs (roundTimeSecs % 60), 0, 59));

      return roundTime;
   };

   // get bot's victim
   auto getMyVictim = [&] () -> String {
      return humanizedName (game.indexOfPlayer (m_lastVictim));
   };

   // get the game name alias
   auto getGameName = [] () -> String {
      String gameName {};

      if (game.is (GameFlags::ConditionZero)) {
         if (::rg.chance (30)) {
            gameName = "CZ";
         }
         else {
            gameName = "Condition Zero";
         }
      }
      else if (game.is (GameFlags::Modern) || game.is (GameFlags::Legacy)) {
         if (::rg.chance (30)) {
            gameName = "CS";
         }
         else {
            gameName = "Counter-Strike";
         }
      }
      return gameName;
   };

   // get enemy or teammate alive
   auto getPlayerAlive = [&] (bool needsEnemy) -> String {
      for (const auto &client : util.getClients ()) {
         if (!(client.flags & ClientFlags::Used) || !(client.flags & ClientFlags::Alive) || client.ent == ent ()) {
            continue;
         }
         const auto playerIndex = game.indexOfPlayer (client.ent);

         if (needsEnemy && m_team != client.team) {
            return humanizedName (playerIndex);
         }
         else if (!needsEnemy && m_team == client.team) {
            if (game.isPlayerEntity (pev->dmg_inflictor)
               && game.getRealPlayerTeam (pev->dmg_inflictor) == m_team) {

               return humanizedName (game.indexOfPlayer (pev->dmg_inflictor));
            }
            return humanizedName (playerIndex);
         }
      }
      return getHighfragPlayer ();
   };
   size_t replaceCounter = 0;

   while (replaceCounter < 6 && (pos = m_chatBuffer.find ('%')) != String::InvalidIndex) {
      const auto replacePosition = pos + 1;

      if (replacePosition > m_chatBuffer.length ()) {
         continue;
      }

      // found one, let's do replace
      switch (m_chatBuffer[replacePosition]) {

         // the highest frag player
      case 'f':
         m_chatBuffer.replace ("%f", getHighfragPlayer ());
         break;

         // current map name
      case 'm':
         m_chatBuffer.replace ("%m", game.getMapName ());
         break;

         // round time
      case 'r':
         m_chatBuffer.replace ("%r", getRoundTime ());
         break;

         // chat reply
      case 's':
         m_chatBuffer.replace ("%s", m_sayTextBuffer.entityIndex != -1 ? humanizedName (m_sayTextBuffer.entityIndex) : getHighfragPlayer ());
         break;

         // last bot victim
      case 'v':
         m_chatBuffer.replace ("%v", getMyVictim ());
         break;

         // game name
      case 'd':
         m_chatBuffer.replace ("%d", getGameName ());
         break;

         // teammate alive
      case 't':
         m_chatBuffer.replace ("%t", getPlayerAlive (false));
         break;

         // enemy alive
      case 'e':
         m_chatBuffer.replace ("%e", getPlayerAlive (true));
         break;

      case 'g':
         m_chatBuffer.replace ("%g", graph.getAuthor ());
         break;
      };
      ++replaceCounter;
   }
   addChatErrors ();
}

bool Bot::checkChatKeywords (String &reply) {
   // this function parse chat buffer, and prepare buffer to keyword searching

   return chatlib.checkKeywords (utf8tools.strToUpper (m_sayTextBuffer.sayText), reply);
}

bool Bot::isReplyingToChat () {
   // this function sends reply to a player

   if (m_sayTextBuffer.entityIndex != -1 && !m_sayTextBuffer.sayText.empty ()) {
      // check is time to chat is good
      if (m_sayTextBuffer.timeNextChat < game.time () + rg (m_sayTextBuffer.chatDelay / 2, m_sayTextBuffer.chatDelay)) {
         String replyText {};

         if (rg.chance (m_sayTextBuffer.chatProbability + rg (40, 70)) && checkChatKeywords (replyText)) {
            prepareChatMessage (replyText);
            pushMsgQueue (BotMsg::Say);

            m_sayTextBuffer.entityIndex = -1;
            m_sayTextBuffer.timeNextChat = game.time () + m_sayTextBuffer.chatDelay;
            m_sayTextBuffer.sayText.clear ();

            return true;
         }
         m_sayTextBuffer.entityIndex = -1;
         m_sayTextBuffer.sayText.clear ();
      }
   }
   return false;
}

void Bot::checkForChat () {
   // say a text every now and then

   if (m_isAlive || !cv_chat || game.is (GameFlags::CSDM)) {
      return;
   }

   // bot chatting turned on?
   if (rg.chance (cv_chat_percent.as <int> ())
      && m_lastChatTime + rg (6.0f, 10.0f) < game.time ()
      && bots.getLastChatTimestamp () + rg (2.5f, 5.0f) < game.time ()
      && !isReplyingToChat ()) {

      if (conf.hasChatBank (Chat::Dead)) {
         StringRef phrase = conf.pickRandomFromChatBank (Chat::Dead);
         bool sayBufferExists = false;

         // search for last messages, sayed
         for (auto &sentence : m_sayTextBuffer.lastUsedSentences) {
            if (phrase.startsWith (sentence)) {
               sayBufferExists = true;
               break;
            }
         }

         if (!sayBufferExists) {
            prepareChatMessage (phrase);
            pushMsgQueue (BotMsg::Say);

            m_lastChatTime = game.time ();
            bots.setLastChatTimestamp (game.time ());

            // add to ignore list
            m_sayTextBuffer.lastUsedSentences.push (phrase);
         }
      }

      // clear the used line buffer every now and then
      if (static_cast <int> (m_sayTextBuffer.lastUsedSentences.length ()) > rg (4, 6)) {
         m_sayTextBuffer.lastUsedSentences.clear ();
      }
   }
}

static void normalizeBotChat (String &line) {
   // Apply the same map-aware abbreviations to direct and AI-generated chat.
   auto words = line.split (" ");
   String modern {};
   for (const auto &word : words) {
      if (!modern.empty ()) modern.append (" ");
      modern.append (modernMapCallout (game.getMapName (), word.chars ()));
   }
   line = modern;
   for (auto &ch : line) {
      if (ch >= 'A' && ch <= 'Z') ch = static_cast <char> (ch + ('a' - 'A'));
   }
   for (int i = static_cast <int> (line.length ()) - 1; i >= 0; --i) {
      if (line[i] == '.') line.erase (i, 1);
   }
}

bool Bot::isSilentSubstitute () const {
   return std::strcmp (engfuncs.pfnInfoKeyValue (engfuncs.pfnGetInfoKeyBuffer (ent ()), "_16c_sub"), "1") == 0;
}

void Bot::sendToChat (StringRef message, bool teamOnly) {
   // this function prints saytext message to all players

   if (isSilentSubstitute () || m_isCreature || m_commsStyle == CommsStyle::RadioOnly || message.empty () || !cv_chat) {
      return;
   }

   String line { message };
   normalizeBotChat (line);
   if (line.empty ()) return;

   // special handling for legacy games
   if (game.is (GameFlags::Legacy)) {
      sendToChatLegacy (line, teamOnly);
   }
   else {
      issueCommand ("%s \"%s\"", teamOnly ? "say_team" : "say", line);
   }
}

bool Bot::complainAboutPing (bool afterDeath) {
   static float nextComplaint = 0.0f;
   const float now = game.time ();
   const auto temperament = pingTemperamentForStyle (m_pingTemperament, m_personality,
      engfuncs.pfnInfoKeyValue (engfuncs.pfnGetInfoKeyBuffer (ent ()), "_16c_chat_style"));
   const bool teamOnly = !game.is (GameFlags::FreeForAll);
   const bool profileEnabled = m_laggingPingBase >= 100
      ? cv_lagging_bot_percent.as <int> () > 0 : cv_medium_ping_bot_percent.as <int> () > 0;
   if (!cv_round_chat || !profileEnabled || !fakeping.hasFeature () || m_laggingPingBase <= 0
      || m_isCreature || m_notStarted || m_commsStyle == CommsStyle::RadioOnly
      || (teamOnly && !bots.hasHumanOnTeam (m_team))
      || (m_team != Team::CT && m_team != Team::Terrorist && teamOnly)
      || !m_speechQueue.empty () || now < nextComplaint
      || (m_lastTacticalChatTime > 0.0f && now < m_lastTacticalChatTime + 10.0f)
      || !shouldComplainAboutPing (temperament, m_ping, afterDeath,
         now, m_nextPingComplaint, rg (0, 99))) return false;

   constexpr const char *deathLines[] = { "%d ping i cant react", "%d ping is rough", "%d ping again bruh", "%d ping im losing it" };
   constexpr const char *roundLines[] = { "still %d ping", "%d ping this is rough", "%d ping already bruh", "%d ping seriously" };
   constexpr const char *mediumLines[] = { "%d ping feels off", "%d ping kinda rough" };
   const int variant = (temperament == PingTemperament::Tilted ? 2 : 0) + rg (0, 1);
   String line {};
   line.assignf (m_ping < 100 ? mediumLines[variant % 2]
      : afterDeath ? deathLines[variant] : roundLines[variant], m_ping);
   // Keep the speech/AI path and its numeric fact checks. This is simulated
   // latency, not measured packet loss or evidence of a server network fault.
   if (teamOnly) {
      if (!sendTeamCallout (line)) return false;
   }
   else sendAddressedReply (line, false);
   m_nextPingComplaint = now + rg (90.0f, 150.0f);
   nextComplaint = now + 30.0f;
   if (cv_comms_debug) logger.message ("[YaPB comms] ping complaint bot=%d ping=%d context=%s",
      m_index, m_ping, afterDeath ? "death" : "round");
   return true;
}

bool Bot::sendTeamCallout (StringRef message, bool direct, bool urgent) {
   if (isSilentSubstitute () || m_commsStyle == CommsStyle::RadioOnly || m_isCreature || message.empty ()
      || game.is (GameFlags::FreeForAll) || !bots.hasHumanOnTeam (m_team)
      || (m_team != Team::Terrorist && m_team != Team::CT)
      || (!urgent && m_lastTacticalChatTime > 0.0f && m_lastTacticalChatTime + 10.0f > game.time ())
      || m_speechQueue.length () >= 4) return false;
   static TacticalCommsGate teamGates[2];
   auto &gate = teamGates[m_team == Team::CT ? 1 : 0];
   String text { message };
   const int event = tacticalPhraseIndex (text.chars ());
   if (!gate.available (game.time (), event)) return false;
   if (event >= 0) {
      const int variant = (gate.previousVariant[event] + rg (1, 2)) % 3;
      gate.previousVariant[event] = variant;
      text = tacticalPhrases[event].variants[variant];
   }
   gate.record (game.time (), event);
   sendAddressedReply (text, true, false, direct);
   return true;
}

bool Bot::sendSpontaneousReply (StringRef message, AiChatCue cue) {
   return sendAddressedReply (message, cue == AiChatCue::TeamFlash, false, false, cue);
}

bool Bot::sendAddressedReply (StringRef message, bool teamOnly, bool fromAi, bool direct, AiChatCue cue) {
   // Purposeful messages work while the old random chat bank is disabled.
   // All callers use fixed strings, never text copied from a player.
   if (isSilentSubstitute () || isSimulatedAway () || m_isCreature || message.empty () || (game.is (GameFlags::FreeForAll) && teamOnly)
      || (teamOnly && !bots.hasHumanOnTeam (m_team))
      || (!fromAi && !direct && cue == AiChatCue::Event && m_lastTacticalChatTime > 0.0f && m_lastTacticalChatTime + 10.0f > game.time ())) {
      return false;
   }
   m_lastTacticalChatTime = game.time ();
   String line { message };
   normalizeBotChat (line);
   if (line.empty () || (cue != AiChatCue::Event && m_speechQueue.length () >= 4)) return false;
   if (!fromAi && !direct && cv_ai_bridge && bots.aiBridgeReady (cue)
      && bots.logAiEvent (this, nullptr, line, teamOnly, true, cue)) return true;
   if (m_speechQueue.length () >= 4) return false;
   m_speechQueue.emplaceLast (QueuedSpeech { line, teamOnly });
   if (m_speechQueue.length () == 1) {
      m_typingUntil = game.time () + cr::clamp (0.25f + static_cast <float> (line.length ()) * 0.018f, 0.45f, 1.25f);
   }
   return true;
}

void Bot::sendToChatLegacy (StringRef message, bool teamOnly) {
   if (isSilentSubstitute ()) return;
   // this function prints saytext message to all players for legacy games (< cs 1.6)

   // note: for some reason using regular say & say_team for sending chat messages on hlds on a legacy games
   // causes buffer overruns somewhere in gamedll Host_Say function, thus crashing the game randomly.
   // so this function mimics what legacy gamedll is doing in their Host_Say.

   bool dedicatedSend = false;

   auto sendChatMsg = [&] (const Client &client, String chatMsg) {
      if (game.isDedicated () && !dedicatedSend) {
         dedicatedSend = true;

         game.print ("%s", chatMsg.trim ());
      }
      auto rcv = bots[client.ent];

      if (rcv != nullptr) {
         rcv->m_sayTextBuffer.entityIndex = m_index;

         rcv->m_sayTextBuffer.sayText = message;
         rcv->m_sayTextBuffer.timeNextChat = game.time () + rcv->m_sayTextBuffer.chatDelay;
         return; // Controlled bots consume the internal buffer; humans receive SayText.
      }

      if (((client.flags & ClientFlags::Alive) && m_isAlive)
         || (!(client.flags & ClientFlags::Alive) && m_isAlive)
         || (!(client.flags & ClientFlags::Alive) && !m_isAlive)) {

         MessageWriter (MSG_ONE, msgs.id (NetMsg::SayText), nullptr, client.ent)
            .writeByte (m_index)
            .writeString (chatMsg.chars ());
      }
   };

   if (teamOnly) {
      StringRef teamName {};

      if (m_team == Team::Terrorist) {
         teamName = "(Terrorist)";
      }
      else if (m_team == Team::CT) {
         teamName = "(Counter-Terrorist)";
      }

      for (const auto &client : util.getClients ()) {
         if (!(client.flags & ClientFlags::Used) || client.team2 != m_team || client.ent == ent ()) {
            continue;
         }
         String chatMsg {};

         if (m_isAlive) {
            chatMsg.appendf ("%c%s %c%s%c :  %s\n", 0x01, teamName, 0x03, pev->netname.chars (), 0x01, message);
         }
         else {
            chatMsg.appendf ("%c*DEAD*%s %c%s%c :  %s\n", 0x01, teamName, 0x03, pev->netname.chars (), 0x01, message);
         }
         sendChatMsg (client, chatMsg);
      }
      return;
   }

   for (const auto &client : util.getClients ()) {
      if (!(client.flags & ClientFlags::Used) || client.ent == ent ()) {
         continue;
      }
      String chatMsg {};

      if (m_isAlive) {
         chatMsg.appendf ("%c%s :  %s\n", 0x02, pev->netname.chars (), message);
      }
      else {
         chatMsg.appendf ("%c*DEAD* %c%s%c :  %s\n", 0x01, 0x03, pev->netname.chars (), 0x01, message);
      }
      sendChatMsg (client, chatMsg);
   }
}
