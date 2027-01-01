-- The rules alone, without input or pictures.
local Board = require("scripts/board")

local Tests = {}

-- Rows as text, from the top, with "." for an empty cell.
local function fill(board, rows)
  for i, text in ipairs(rows) do
    local row = #rows - i + 1
    for column = 1, Board.WIDTH do
      board.rows[row][column] = text:sub(column, column) ~= "." and "J" or nil
    end
  end
end

local function count(board)
  local cells = 0
  for row = 1, Board.HEIGHT do
    for column = 1, Board.WIDTH do
      if board.rows[row][column] then cells = cells + 1 end
    end
  end
  return cells
end

function Tests.each_piece_has_four_cells_in_each_rotation(t)
  for _, kind in ipairs(Board.KINDS) do
    for rotation = 1, 4 do
      local seen = {}
      Board.each_cell({ kind = kind, x = 4, y = 10, rotation = rotation },
                      function(column, row) seen[column .. "," .. row] = true end)
      local cells = 0
      for _ in pairs(seen) do cells = cells + 1 end
      t:equal(cells, 4, kind .. rotation)
    end
  end
end

function Tests.all_kinds_come_before_one_repeats(t)
  local board = Board.new()
  for _ = 1, 5 do
    local seen = {}
    for _ = 1, 7 do
      t:check(not seen[board.piece.kind], "a kind came twice")
      seen[board.piece.kind] = true
      board:spawn()
    end
  end
end

function Tests.pieces_stop_at_the_walls(t)
  for _, kind in ipairs(Board.KINDS) do
    local board = Board.new({ kind })
    for _ = 1, 20 do board:move(-1, 0) end
    local left = 99
    Board.each_cell(board.piece, function(x) left = math.min(left, x) end)
    t:equal(left, 1, kind)
    for _ = 1, 20 do board:move(1, 0) end
    local right = 0
    Board.each_cell(board.piece, function(x) right = math.max(right, x) end)
    t:equal(right, 10, kind)
  end
end

function Tests.turning_four_times_changes_nothing(t)
  for _, kind in ipairs(Board.KINDS) do
    for _, direction in ipairs({ 1, -1 }) do
      local board = Board.new({ kind })
      for _ = 1, 8 do board:move(0, -1) end
      local x, y = board.piece.x, board.piece.y
      for _ = 1, 4 do t:check(board:rotate(direction), kind) end
      t:equal({ board.piece.x, board.piece.y, board.piece.rotation }, { x, y, 1 })
    end
  end
end

function Tests.a_piece_at_a_wall_kicks_off_it(t)
  local board = Board.new({ "I" })
  for _ = 1, 5 do board:move(0, -1) end
  t:check(board:rotate(1))
  for _ = 1, 9 do board:move(-1, 0) end
  t:check(board:rotate(1), "it turns at the wall")
  t:check(board:fits(board.piece))
end

function Tests.the_t_turns_into_a_gap(t)
  local board = Board.new({ "T" })
  fill(board, { "...JJ.....",
                "....JJJJJJ",
                "J...JJJJJJ",
                "JJ.JJJJJJJ" })
  board.piece = { kind = "T", rotation = 2, x = 2, y = 1 }
  t:check(board:fits(board.piece))
  t:check(board:rotate(1), "it turns")
  t:equal(board.piece.rotation, 3)
  t:equal(#board:lock(), 2, "rows")
end

function Tests.rows_give_points_and_disappear(t)
  local points = { 100, 300, 500, 800 }
  for rows = 1, 4 do
    local board = Board.new({ "I", "O" })
    local text = {}
    for i = 1, rows do text[i] = "JJJJJJJJJ." end
    fill(board, text)
    board:rotate(1)
    for _ = 1, 9 do board:move(1, 0) end
    while board:move(0, -1) do end
    local full = board:lock()
    t:equal(#full, rows)
    t:equal(board.piece, nil, "nothing falls until the rows are gone")
    board:clear(full)
    t:equal(board.score, points[rows])
    t:equal(board.lines, rows)
    t:equal(count(board), 4 - rows, "what is left of the piece")
    t:equal(board.piece.kind, "O")
  end
end

function Tests.what_is_above_a_row_falls(t)
  local board = Board.new({ "I" })
  fill(board, { "J.........", "JJJJJJJJJJ", ".J........" })
  board:clear({ 2 })
  t:check(board.rows[1][2] and not board.rows[1][1])
  t:check(board.rows[2][1], "the top row moved down")
  t:equal(count(board), 2)
  t:equal(#board.rows, Board.HEIGHT)
end

function Tests.levels_rise_every_ten_rows(t)
  local board = Board.new()
  for _ = 1, 9 do board:clear({ 1 }) end
  t:equal(board.level, 1)
  board:clear({ 1 })
  t:equal(board.level, 2)
  t:equal(board.score, 1000)
  board:clear({ 1 })
  t:equal(board.score, 1200, "points depend on the level")
end

function Tests.dropping_gives_points(t)
  local board = Board.new({ "O" })
  local height = board.piece.y - 1
  board:soft_drop()
  t:equal(board.score, 1)
  board:hard_drop()
  t:equal(board.score, 1 + 2 * (height - 1))
  t:equal(board.piece.y, 1)
end

function Tests.holding_works_once_per_piece(t)
  local board = Board.new({ "T", "I", "S" })
  t:check(board:hold())
  t:equal(board.held, "T")
  t:equal(board.piece.kind, "I")
  t:check(not board:hold(), "not twice")
  board:hard_drop()
  board:lock()
  t:check(board:hold())
  t:equal(board.piece.kind, "T")
  t:equal(board.held, "S")
end

function Tests.a_full_board_ends_the_game(t)
  local board = Board.new({ "O", "O" })
  for _ = 1, 30 do
    if board.is_over then break end
    board:hard_drop()
    board:lock()
    if not board.is_over then board:spawn("O") end
  end
  t:check(board.is_over)
  t:check(not board:move(-1, 0), "nothing moves any more")
  t:check(not board:rotate(1))
  t:check(not board:hold())
end

return Tests
