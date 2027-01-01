-- The whole game, played with its controls.
local Tests = {}

local function start(t, first)
  t:step(2)
  local game = Scene.find("stage"):script("game")
  game:restart(first)
  return game
end

-- Full but for the last column.
local function nearly_fill(game, rows)
  for row = 1, rows do
    for column = 1, 9 do game.board.rows[row][column] = "J" end
  end
end

function Tests.pieces_fall_by_themselves(t)
  local game = start(t, { "O" })
  local y = game.board.piece.y
  t:step(125)
  t:near(game.board.piece.y, y - 2, 0)
end

function Tests.keys_move_and_turn(t)
  local game = start(t, { "T" })
  local x = game.board.piece.x
  t:tap("left")
  t:equal(game.board.piece.x, x - 1)
  t:tap("right")
  t:tap("right")
  t:equal(game.board.piece.x, x + 1)
  t:tap("rotate")
  t:equal(game.board.piece.rotation, 2)
  t:tap("rotate_back")
  t:equal(game.board.piece.rotation, 1)
end

function Tests.a_held_key_repeats(t)
  local game = start(t, { "O" })
  t:press("left")
  t:step(8)
  t:equal(game.board.piece.x, 4, "one step at first")
  t:step(30)
  t:release("left")
  t:equal(game.board.piece.x, 1, "then to the wall")
end

function Tests.a_piece_locks_after_it_rests(t)
  local game = start(t, { "O", "I" })
  t:press("down")
  t:step(60)
  t:release("down")
  t:equal(game.board.piece.kind, "O", "there is time to move it")
  t:step(40)
  t:equal(game.board.piece.kind, "I")
  t:check(game.board.rows[1][5] and game.board.rows[2][6])
end

function Tests.turning_does_not_keep_a_piece_forever(t)
  local game = start(t, { "T", "O" })
  t:press("down")
  t:step(60)
  t:release("down")
  for _ = 1, 400 do
    if game.board.piece.kind ~= "T" then return end
    t:tap("rotate", 2)
  end
  t:check(false, "it never locked")
end

function Tests.a_full_row_disappears_and_counts(t)
  local game = start(t, { "I", "O" })
  nearly_fill(game, 4)
  t:tap("rotate")
  t:press("right")
  t:step(40)
  t:release("right")
  local before = game.board.score
  t:tap("drop")
  t:step(30)
  t:equal(game.board.lines, 4)
  t:check(game.board.score >= before + 800)
  t:equal(game.board.rows[1], {})
  t:equal(Scene.find("lines_text").UiText.text, "4")
  t:equal(Scene.find("score_text").UiText.text, tostring(game.board.score))
end

function Tests.pausing_stops_the_game(t)
  local game = start(t, { "T" })
  t:tap("pause")
  local y = game.board.piece.y
  t:step(200)
  t:tap("left")
  t:equal(game.board.piece.y, y)
  t:equal(Scene.find("title_text").UiText.text, "PAUSED")
  t:tap("pause")
  t:step(100)
  t:check(game.board.piece.y < y)
  t:equal(Scene.find("title_text").UiText.text, "")
end

function Tests.the_game_ends_and_starts_again(t)
  local game = start(t)
  for _ = 1, 40 do
    if game.board.is_over then break end
    t:tap("drop")
  end
  t:check(game.board.is_over)
  local score = game.board.score
  t:step(5)
  t:equal(Scene.find("title_text").UiText.text, "GAME OVER")
  t:tap("drop")
  t:equal(game.board.score, score, "nothing more happens")
  t:tap("restart")
  t:check(not game.board.is_over)
  t:equal(game.board.score, 0)
  t:equal(game.board.rows[1], {})
  t:equal(Scene.find("title_text").UiText.text, "")
  t:equal(game.best, score, "the best score stays")
  t:equal(Save.get("best"), score)
end

function Tests.each_block_is_shown_where_it_is(t)
  local game = start(t, { "O", "T" })
  t:tap("drop")
  t:step(2)
  local shown = 0
  for row = 1, 20 do
    for column = 1, 10 do
      if game.cells[row][column].MeshRenderer.visible then shown = shown + 1 end
    end
  end
  t:equal(shown, 4)
  t:check(game.cells[1][5].MeshRenderer.visible)
end

-- Many random keys: no script error, and every rule still holds.
function Tests.random_keys_break_nothing(t)
  local game = start(t)
  Random.seed(7)
  local keys = { "left", "right", "down", "rotate", "rotate_back", "drop",
                 "hold", "pause", "restart" }
  for _ = 1, 500 do
    t:tap(Random.pick(keys), Random.int(1, 6))
    local board = game.board
    t:equal(#board.rows, 22)
    if board.piece and not board.is_over then
      t:check(board:fits(board.piece), "a piece is inside another")
    end
  end
end

return Tests
