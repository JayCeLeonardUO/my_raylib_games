// Game logic for entity_demo: the rules the gameplay traits follow each frame. Everything in
// update() (update.c) is engine side; game-specific trait behaviour goes here.
//
// Unity-build style: main.cpp #includes this file inside namespace GameCtxAPI, above update.c's
// update(), so it sees ctx, Entity and the trait macros. It is C++ despite the extension and is
// not compiled on its own.
//
// What is in here now is a sketch of Texas hold'em, to show how a card game can be built from
// traits alone:
//
//   - Where a card is, is a trait: CARD_IN_DECK, CARD_IN_HAND or CARD_ON_BOARD (exactly one).
//   - The stage of the hand is not stored anywhere. It is read back from the traits each time:
//     no hole cards -> deal, fewer than five board cards -> flop/turn/river, five -> showdown,
//     a POKER_WINNER present -> gather the cards for the next hand.
//   - Input is a trait too: POKER_ADVANCE is a one-shot command. Adding it to the table does the
//     next step and the rule removes it again.
//   - Ownership reuses the engine: a card's spawner is its player (or the table), so update()
//     already moves it along with its owner.
//
// Try it from the Lua console (indices are the entity list positions):
//   trait_add(<i>, "poker_table")     that entity becomes the table and a deck appears on it
//   trait_add(<j>, "poker_player")    seat two or more entities
//   trait_add(<i>, "poker_advance")   deal, flop, turn, river, showdown, new hand
//   trait_add(<j>, "poker_folded")    that player is out of the hand
// Betting is not modelled.

// ---- card data --------------------------------------------------------------------------------
// A trait is one bit, so rank and suit need real fields. Cards borrow the grid ints; only these
// two accessors know that, so giving cards their own fields later is a two-line change.
inline int& card_rank(Entity& e) {
  return e.gx;
} // 2..14, 14 = ace
inline int& card_suit(Entity& e) {
  return e.gy;
} // 0..3

inline constexpr const char* CARD_RANK_NAMES[15] = {"?",    "?",    "Two",   "Three", "Four",
                                                    "Five", "Six",  "Seven", "Eight", "Nine",
                                                    "Ten",  "Jack", "Queen", "King",  "Ace"};
inline constexpr const char* CARD_SUIT_NAMES[4] = {"Clubs", "Diamonds", "Hearts", "Spades"};
inline constexpr const char* POKER_HAND_NAMES[9] = {
    "high card", "a pair",       "two pair",       "three of a kind", "a straight",
    "a flush",   "a full house", "four of a kind", "a straight flush"};
inline constexpr int POKER_SCORE_BASE = 15 * 15 * 15 * 15 * 15; // score / base = hand category

/**
 * @brief Score the best five-card poker hand in up to seven cards. A higher score wins, equal
 *        scores tie. score / POKER_SCORE_BASE indexes POKER_HAND_NAMES.
 */
inline int poker_score(const int* rank, const int* suit, int n) {
  int rank_n[15] = {}, suit_n[4] = {};
  unsigned suit_mask[4] = {}, all_mask = 0; // bit r set = a card of rank r is present
  for (int i = 0; i < n; i++) {
    rank_n[rank[i]]++;
    suit_n[suit[i]]++;
    suit_mask[suit[i]] |= 1u << rank[i];
    all_mask |= 1u << rank[i];
  }

  // highest card of the best five-in-a-row in a rank mask, or 0. The ace also plays low.
  auto straight_top = [](unsigned m) {
    if (m & (1u << 14))
      m |= 1u << 1;
    for (int top = 14; top >= 5; top--) {
      unsigned run = 0x1Fu << (top - 4);
      if ((m & run) == run)
        return top;
    }
    return 0;
  };
  // category first, then up to five ranks, most significant first
  auto pack = [](int category, const int* ranks, int count) {
    int s = category;
    for (int i = 0; i < 5; i++)
      s = s * 15 + (i < count ? ranks[i] : 0);
    return s;
  };
  // for each wanted group size, the highest rank not used yet that has that many copies
  auto take = [&](const int* sizes, int count, int* out) {
    bool used[15] = {};
    for (int i = 0; i < count; i++) {
      int found = 0;
      for (int r = 14; r >= 2 && !found; r--)
        if (!used[r] && rank_n[r] >= sizes[i])
          found = r;
      if (!found)
        return false;
      used[found] = true;
      out[i] = found;
    }
    return true;
  };

  int flush = -1;
  for (int s = 0; s < 4; s++)
    if (suit_n[s] >= 5)
      flush = s;

  static const int QUADS[] = {4, 1}, FULL[] = {3, 2}, TRIPS[] = {3, 1, 1}, TWO_PAIR[] = {2, 2, 1},
                   PAIR[] = {2, 1, 1, 1}, HIGH[] = {1, 1, 1, 1, 1};
  int k[5] = {};
  if (flush >= 0) {
    if (int top = straight_top(suit_mask[flush]))
      return pack(8, &top, 1);
  }
  if (take(QUADS, 2, k))
    return pack(7, k, 2);
  if (take(FULL, 2, k))
    return pack(6, k, 2);
  if (flush >= 0) {
    int count = 0;
    for (int r = 14; r >= 2 && count < 5; r--)
      if (suit_mask[flush] >> r & 1)
        k[count++] = r;
    return pack(5, k, 5);
  }
  if (int top = straight_top(all_mask))
    return pack(4, &top, 1);
  if (take(TRIPS, 3, k))
    return pack(3, k, 3);
  if (take(TWO_PAIR, 3, k))
    return pack(2, k, 3);
  if (take(PAIR, 4, k))
    return pack(1, k, 4);
  take(HIGH, 5, k);
  return pack(0, k, 5);
}

// ---- small helpers ----------------------------------------------------------------------------

/** @brief Announce a poker event: floating label, game console and the log. */
inline void poker_say(const char* text) {
  spawn_label(text);
  GameConsoleAPI::print(text);
  TraceLog(LOG_INFO, "poker: %s", text);
}

inline const char* poker_name(Entity& e) {
  return e.model.valid() ? e.model.name : e._debug_name;
}

/** @brief Turn a card face up or down. Only a face-up card shows its name on hover. */
inline void card_set_face(Entity& card, bool up) {
  DECLARE_TRAIT(CARD_FACE_UP, "poker: this card is visible; it shows its name in the hover card");
  if (up) {
    ADD_TRAIT(card, CARD_FACE_UP);
    ADD_TRAIT(card, HOVER_CARD);
  } else {
    RM_TRAIT(card, CARD_FACE_UP);
    RM_TRAIT(card, HOVER_CARD);
  }
  card.model = ModelAPI::instance(up ? "card_face" : "card_back");
}

/**
 * @brief Move a card to a new place: `where` becomes its one location trait and `owner` (a player
 *        or the table) its spawner, so the engine keeps it at `offset` from the owner.
 */
inline void card_move(Entity& card, TraitId where, Entity& owner, Vector3 offset, bool face_up) {
  DECLARE_TRAIT(CARD_IN_DECK, "poker: card location: in the deck, not dealt");
  DECLARE_TRAIT(CARD_IN_HAND, "poker: card location: a hole card; its spawner is the player");
  DECLARE_TRAIT(CARD_ON_BOARD, "poker: card location: a community card on the table");
  RM_TRAIT(card, CARD_IN_DECK);
  RM_TRAIT(card, CARD_IN_HAND);
  RM_TRAIT(card, CARD_ON_BOARD);
  TraitAPI::apply(card, where);
  card.spawner = owner.this_ref();
  card.parent_offset = offset;
  card.position = Vector3Add(owner.position, offset);
  card_set_face(card, face_up);
}

/** @brief Take a random card out of `deck` (a list of CARD_IN_DECK refs). Shuffling for free. */
inline thing_ref poker_draw(std::vector<thing_ref>& deck) {
  if (deck.empty())
    return thing_ref::get_nil_ref();
  int i = GetRandomValue(0, (int)deck.size() - 1);
  thing_ref card = deck[i];
  deck[i] = deck.back();
  deck.pop_back();
  return card;
}

/**
 * @brief Forget game state that lives outside the entities. Called by reset_level() (main.cpp)
 *        when a level is unloaded, after every entity has been removed.
 *
 * Empty on purpose: poker keeps all of its state in entity traits, so removing the entities
 * already reset it. A static or global added for game logic later must be cleared here.
 */
inline void game_reset() {
}

/** @brief Per-frame game logic. Called by update() after the engine logic, before rendering. */
inline void game_update() {
  DECLARE_TRAIT(POKER_TABLE, "poker: the table; a deck appears on it and the hand is played here");
  DECLARE_TRAIT(POKER_ADVANCE,
                "poker: one-shot command on the table: play the next step, then it clears itself");
  DECLARE_TRAIT(POKER_PLAYER, "poker: a seat; gets two hole cards each hand");
  DECLARE_TRAIT(POKER_FOLDED, "poker: this player is out of the current hand");
  DECLARE_TRAIT(POKER_WINNER, "poker: won the last showdown; cleared when the next hand starts");
  DECLARE_TRAIT(IS_CARD, "poker: a playing card; rank and suit via card_rank() / card_suit()");

  //
  // read the state of the game back from the traits
  //

  thing_ref table_ref = thing_ref::get_nil_ref();
  std::vector<thing_ref> players, cards, deck, hole, board;
  bool has_winner = false;
  for (auto& e : ctx.entities) {
    if (HAS_TRAIT(e, POKER_TABLE) && table_ref == thing_ref::get_nil_ref())
      table_ref = e.this_ref();
    if (HAS_TRAIT(e, POKER_PLAYER))
      players.push_back(e.this_ref());
    if (HAS_TRAIT(e, POKER_WINNER))
      has_winner = true;
    if (!HAS_TRAIT(e, IS_CARD))
      continue;
    cards.push_back(e.this_ref());
    if (HAS_TRAIT(e, CARD_IN_DECK))
      deck.push_back(e.this_ref());
    if (HAS_TRAIT(e, CARD_IN_HAND))
      hole.push_back(e.this_ref());
    if (HAS_TRAIT(e, CARD_ON_BOARD))
      board.push_back(e.this_ref());
  }
  if (table_ref == thing_ref::get_nil_ref())
    return; // no table, no poker
  Entity& table = ctx.entities[table_ref];

  auto deck_offset = [](int i) { return Vector3{-1.5f, 0.012f * (float)i, 0.0f}; };

  //
  // a table with no cards yet: make the deck
  //

  if (cards.empty()) {
    ModelAPI::load("card_back", GenMeshCube(0.6f, 0.02f, 0.9f));
    ModelAPI::load("card_face", GenMeshCube(0.6f, 0.02f, 0.9f));
    ModelAPI::get("card_back")->materials[0].maps[MATERIAL_MAP_DIFFUSE].color = {150, 30, 40, 255};
    ModelAPI::get("card_face")->materials[0].maps[MATERIAL_MAP_DIFFUSE].color = {240, 236, 220,
                                                                                 255};
    for (int i = 0; i < 52; i++) {
      thing_ref ref = spawn({.model_name = "card_back", .debug_name = "card"});
      auto& card = ctx.entities[ref];
      if (!card)
        break; // entity list is full
      card.flags.is_collidable = 0;
      card_rank(card) = 2 + i % 13;
      card_suit(card) = i / 13;
      snprintf(card.log_text.data(), card.log_text.size(), "%s of %s",
               CARD_RANK_NAMES[card_rank(card)], CARD_SUIT_NAMES[card_suit(card)]);
      ADD_TRAIT(card, IS_CARD);
      card_move(card, TraitId::CARD_IN_DECK, table, deck_offset(i), false);
    }
    poker_say("deck ready: seat players with poker_player, then poker_advance the table");
    return;
  }

  //
  // standing rule, every frame: a folded player's hole cards lie face down
  //

  for (thing_ref ref : hole) {
    auto& card = ctx.entities[ref];
    auto& owner = ctx.entities[card.spawner];
    if (owner && HAS_TRAIT(owner, POKER_FOLDED) && HAS_TRAIT(card, CARD_FACE_UP))
      card_set_face(card, false);
  }

  //
  // POKER_ADVANCE: play the next step. Which step that is, follows from the traits above.
  //

  if (!HAS_TRAIT(table, POKER_ADVANCE))
    return;
  RM_TRAIT(table, POKER_ADVANCE);

  // last hand is over: gather every card and clear the per-hand player traits
  if (has_winner) {
    int i = 0;
    for (thing_ref ref : cards)
      card_move(ctx.entities[ref], TraitId::CARD_IN_DECK, table, deck_offset(i++), false);
    for (thing_ref ref : players) {
      RM_TRAIT(ctx.entities[ref], POKER_WINNER);
      RM_TRAIT(ctx.entities[ref], POKER_FOLDED);
    }
    poker_say("new hand: cards are back in the deck");
    return;
  }

  // nobody holds cards: deal two to every player
  if (hole.empty()) {
    if (players.size() < 2) {
      poker_say("poker needs at least two entities with poker_player");
      return;
    }
    for (thing_ref player_ref : players) {
      auto& player = ctx.entities[player_ref];
      for (int i = 0; i < 2; i++) {
        if (auto& card = ctx.entities[poker_draw(deck)])
          card_move(card, TraitId::CARD_IN_HAND, player, {-0.35f + 0.7f * (float)i, 0.0f, 1.0f},
                    true);
      }
    }
    poker_say("hole cards dealt");
    return;
  }

  // board not full: flop (three cards), then turn and river (one each)
  if (board.size() < 5) {
    int deal = board.empty() ? 3 : 1;
    for (int i = 0; i < deal; i++) {
      int slot = (int)board.size() + i;
      if (auto& card = ctx.entities[poker_draw(deck)])
        card_move(card, TraitId::CARD_ON_BOARD, table, {-1.6f + 0.8f * (float)slot, 0.0f, 1.5f},
                  true);
    }
    poker_say(board.empty() ? "the flop" : board.size() == 3 ? "the turn" : "the river");
    return;
  }

  // showdown: every player still in scores their two cards plus the board; best score wins
  int best = -1;
  std::vector<thing_ref> winners;
  for (thing_ref player_ref : players) {
    if (HAS_TRAIT(ctx.entities[player_ref], POKER_FOLDED))
      continue;
    int rank[7], suit[7], n = 0;
    auto add = [&](thing_ref ref) {
      auto& card = ctx.entities[ref];
      if (card && n < 7) {
        rank[n] = card_rank(card);
        suit[n] = card_suit(card);
        n++;
      }
    };
    for (thing_ref ref : board)
      add(ref);
    for (thing_ref ref : hole)
      if (ctx.entities[ref].spawner == player_ref)
        add(ref);
    int score = poker_score(rank, suit, n);
    if (score > best) {
      best = score;
      winners.clear();
    }
    if (score == best)
      winners.push_back(player_ref);
  }
  if (winners.empty()) {
    poker_say("everyone folded");
    for (thing_ref ref : players)
      ADD_TRAIT(ctx.entities[ref], POKER_WINNER); // so the next advance starts a new hand
    return;
  }
  for (thing_ref ref : winners) {
    auto& winner = ctx.entities[ref];
    ADD_TRAIT(winner, POKER_WINNER);
    poker_say(TextFormat("%s %s with %s", poker_name(winner), winners.size() > 1 ? "ties" : "wins",
                         POKER_HAND_NAMES[best / POKER_SCORE_BASE]));
  }
}

/**
 * @brief ImGui window for the game logic: shows the poker hand and lets you play it. Called by
 *        draw_imgui() (main.cpp) between rlImGuiBegin() and rlImGuiEnd().
 *
 * The buttons only add or remove traits; game_update() does the work on the next frame, the same
 * way it does for trait_add() from the Lua console.
 */
inline void game_control_panel() {
  if (!ImGui::Begin("Game")) {
    ImGui::End();
    return;
  }

  // read the hand back from the traits, like game_update() does
  thing_ref table_ref = thing_ref::get_nil_ref();
  std::vector<thing_ref> players, hole, board;
  int in_deck = 0;
  bool has_winner = false;
  for (auto& e : ctx.entities) {
    if (HAS_TRAIT(e, POKER_TABLE) && table_ref == thing_ref::get_nil_ref())
      table_ref = e.this_ref();
    if (HAS_TRAIT(e, POKER_PLAYER))
      players.push_back(e.this_ref());
    if (HAS_TRAIT(e, POKER_WINNER))
      has_winner = true;
    if (HAS_TRAIT(e, CARD_IN_DECK))
      in_deck++;
    if (HAS_TRAIT(e, CARD_IN_HAND))
      hole.push_back(e.this_ref());
    if (HAS_TRAIT(e, CARD_ON_BOARD))
      board.push_back(e.this_ref());
  }

  if (table_ref == thing_ref::get_nil_ref()) {
    ImGui::TextWrapped("No poker table. Select an entity and tick POKER_TABLE in its Traits list.");
    ImGui::End();
    return;
  }
  Entity& table = ctx.entities[table_ref];

  // the one action: what the next POKER_ADVANCE will do
  const char* next = has_winner          ? "New hand"
                     : hole.empty()      ? "Deal"
                     : board.empty()     ? "Flop"
                     : board.size() == 3 ? "Turn"
                     : board.size() == 4 ? "River"
                                         : "Showdown";
  if (ImGui::Button(next, {140, 0}))
    ADD_TRAIT(table, POKER_ADVANCE);
  ImGui::SameLine();
  ImGui::Text("deck: %d", in_deck);

  ImGui::SeparatorText("Board");
  if (board.empty())
    ImGui::TextDisabled("no cards yet");
  for (thing_ref ref : board)
    ImGui::BulletText("%s", ctx.entities[ref].log_text.data());

  ImGui::SeparatorText("Players");
  if (players.size() < 2)
    ImGui::TextDisabled("poker needs at least two POKER_PLAYER entities");
  int seat = 0;
  for (thing_ref player_ref : players) {
    auto& player = ctx.entities[player_ref];
    ImGui::PushID(seat);
    ImGui::Text("%d  %s%s", ++seat, poker_name(player),
                HAS_TRAIT(player, POKER_WINNER) ? "  (winner)" : "");
    ImGui::SameLine(220);
    bool folded = HAS_TRAIT(player, POKER_FOLDED);
    if (ImGui::Checkbox("folded", &folded)) {
      if (folded) {
        ADD_TRAIT(player, POKER_FOLDED);
      } else {
        RM_TRAIT(player, POKER_FOLDED);
        for (thing_ref ref : hole) // unfolding: the standing rule only turns cards down
          if (ctx.entities[ref].spawner == player_ref)
            card_set_face(ctx.entities[ref], true);
      }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("select"))
      ctx.selected = player_ref;
    for (thing_ref ref : hole) {
      auto& card = ctx.entities[ref];
      if (card.spawner == player_ref)
        ImGui::BulletText("%s", HAS_TRAIT(card, CARD_FACE_UP) ? card.log_text.data() : "face down");
    }
    ImGui::PopID();
  }
  ImGui::End();
}
