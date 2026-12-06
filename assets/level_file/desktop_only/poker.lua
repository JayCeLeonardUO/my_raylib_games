-- ============================================================
-- poker scene, desktop only (rules live in src/scratch/entity_demo/game.c)
-- a dealer marker with poker_table and three seats with poker_player.
-- game.c puts the deck beside the table on the first frame.
-- play a hand step by step from the console with poker_next().
-- ============================================================

load_primitive("poker_table", "cube", 1.0, 0.2, 1.0)
color("poker_table", 40, 130, 80)
load_primitive("poker_seat", "cylinder", 0.4, 1.0, 16)
color("poker_seat", 230, 180, 70)

poker_table = spawn("poker_table", 0, 0, 0)
set_text(poker_table, "poker table: poker_next() plays the next step")
trait_add(poker_table, "poker_table")

poker_seats = {}
for n, x in ipairs({ -4, 0, 4 }) do
  local seat = spawn("poker_seat", x, 0, -3.5)
  set_text(seat, "poker seat " .. n .. ": poker_fold(" .. n .. ") folds this hand")
  trait_add(seat, "poker_player")
  poker_seats[n] = seat
end

-- deal -> flop -> turn -> river -> showdown -> new hand
function poker_next()
  trait_add(poker_table, "poker_advance")
end

-- seat n (1..3) is out of the current hand
function poker_fold(n)
  trait_add(poker_seats[n], "poker_folded")
end

-- lit by the camera-relative three-point shader; hovering shows the text set above
for i = 0, entity_count() - 1 do
  trait_add(i, "three_point_lit")
  trait_add(i, "hover_card")
end
light_scheme("Studio Neutral")

console_print("poker: table + 3 seats. poker_next() to play, poker_fold(n) to fold")
