-- The rules of Tetris, without input, time or pictures.
--
-- Columns are 1 to 10 from the left, and rows 1 to 22 from the bottom. Pieces
-- appear in the two rows above the visible 20.

local Board = { WIDTH = 10, HEIGHT = 22, VISIBLE = 20 }
Board.__index = Board

Board.KINDS = { "I", "O", "T", "S", "Z", "J", "L" }

-- Cells of each piece in its four rotations, as {column, row} in a box whose
-- lower left corner is the position of the piece.
local BOXES = {
  I = { 4, { { 0, 2 }, { 1, 2 }, { 2, 2 }, { 3, 2 } } },
  O = { 2, { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } } },
  T = { 3, { { 0, 1 }, { 1, 1 }, { 2, 1 }, { 1, 2 } } },
  S = { 3, { { 0, 1 }, { 1, 1 }, { 1, 2 }, { 2, 2 } } },
  Z = { 3, { { 0, 2 }, { 1, 2 }, { 1, 1 }, { 2, 1 } } },
  J = { 3, { { 0, 2 }, { 0, 1 }, { 1, 1 }, { 2, 1 } } },
  L = { 3, { { 2, 2 }, { 0, 1 }, { 1, 1 }, { 2, 1 } } },
}

Board.CELLS = {}
for kind, box in pairs(BOXES) do
  local size, cells = box[1], box[2]
  local rotations = { cells }
  for turn = 2, 4 do
    local turned = {}
    for i, cell in ipairs(rotations[turn - 1]) do
      turned[i] = { cell[2], size - 1 - cell[1] }
    end
    rotations[turn] = turned
  end
  Board.CELLS[kind] = rotations
end

-- Where a piece may move to when it has no room to turn (the usual "SRS").
-- By the rotation before, for turning clockwise. The other way is the reverse.
local KICKS = {
  { { 0, 0 }, { -1, 0 }, { -1, 1 }, { 0, -2 }, { -1, -2 } },
  { { 0, 0 }, { 1, 0 }, { 1, -1 }, { 0, 2 }, { 1, 2 } },
  { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, -2 }, { 1, -2 } },
  { { 0, 0 }, { -1, 0 }, { -1, -1 }, { 0, 2 }, { -1, 2 } },
}
local KICKS_I = {
  { { 0, 0 }, { -2, 0 }, { 1, 0 }, { -2, -1 }, { 1, 2 } },
  { { 0, 0 }, { -1, 0 }, { 2, 0 }, { -1, 2 }, { 2, -1 } },
  { { 0, 0 }, { 2, 0 }, { -1, 0 }, { 2, 1 }, { -1, -2 } },
  { { 0, 0 }, { 1, 0 }, { -2, 0 }, { 1, -2 }, { -2, 1 } },
}

local POINTS = { 100, 300, 500, 800 }

-- `first` are the kinds of the first pieces, for tests.
function Board.new(first)
  local self = setmetatable({
    rows = {}, queue = {}, held = nil, may_hold = true,
    score = 0, lines = 0, level = 1, is_over = false,
  }, Board)
  for row = 1, Board.HEIGHT do self.rows[row] = {} end
  for _, kind in ipairs(first or {}) do table.insert(self.queue, kind) end
  self:spawn()
  return self
end

-- All seven kinds come before any comes again.
function Board:fill_queue()
  while #self.queue < 7 do
    local bag = { table.unpack(Board.KINDS) }
    for i = #bag, 2, -1 do
      local j = Random.int(1, i)
      bag[i], bag[j] = bag[j], bag[i]
    end
    for _, kind in ipairs(bag) do table.insert(self.queue, kind) end
  end
end

function Board:spawn(kind)
  if not kind then
    self:fill_queue()
    kind = table.remove(self.queue, 1)
    self:fill_queue()
  end
  local piece = { kind = kind, rotation = 1, x = 4, y = 20 }
  if kind == "O" then piece.x = 5; piece.y = 21 end
  if kind == "I" then piece.y = 19 end
  self.piece = piece
  if not self:fits(piece) then
    self.is_over = true
  else
    self:move(0, -1)  -- Into sight at once.
  end
end

-- Calls `visit(column, row)` for each cell of a piece.
function Board.each_cell(piece, visit)
  for _, cell in ipairs(Board.CELLS[piece.kind][piece.rotation]) do
    visit(piece.x + cell[1], piece.y + cell[2])
  end
end

function Board:fits(piece)
  local fits = true
  Board.each_cell(piece, function(column, row)
    if column < 1 or column > Board.WIDTH or row < 1 then
      fits = false
    elseif self.rows[row] and self.rows[row][column] then
      fits = false
    end
  end)
  return fits
end

local function moved(piece, x, y, rotation)
  return { kind = piece.kind, x = piece.x + x, y = piece.y + y,
           rotation = rotation or piece.rotation }
end

function Board:move(x, y)
  if self.is_over then return false end
  local piece = moved(self.piece, x, y)
  if not self:fits(piece) then return false end
  self.piece = piece
  return true
end

-- `direction` is 1 for clockwise and -1 for the other way.
function Board:rotate(direction)
  if self.is_over then return false end
  local piece = self.piece
  if piece.kind == "O" then return true end
  local from = piece.rotation
  local to = (from - 1 + direction) % 4 + 1
  local kicks = (piece.kind == "I" and KICKS_I or KICKS)[direction > 0 and from or to]
  for _, kick in ipairs(kicks) do
    local turned = moved(piece, kick[1] * direction, kick[2] * direction, to)
    if self:fits(turned) then
      self.piece = turned
      return true
    end
  end
  return false
end

-- Where the piece would land.
function Board:ghost()
  local ghost = moved(self.piece, 0, 0)
  while true do
    local lower = moved(ghost, 0, -1)
    if not self:fits(lower) then return ghost end
    ghost = lower
  end
end

function Board:is_resting()
  return not self:fits(moved(self.piece, 0, -1))
end

function Board:soft_drop()
  if not self:move(0, -1) then return false end
  self.score = self.score + 1
  return true
end

function Board:hard_drop()
  if self.is_over then return end
  local ghost = self:ghost()
  self.score = self.score + 2 * (self.piece.y - ghost.y)
  self.piece = ghost
end

function Board:hold()
  if self.is_over or not self.may_hold then return false end
  local before = self.held
  self.held = self.piece.kind
  self:spawn(before)
  self.may_hold = false
  return true
end

-- Makes the piece a part of the board, and returns the full rows, from the top.
-- They stay until `clear`. Without any, the next piece appears.
function Board:lock()
  local hidden = true
  Board.each_cell(self.piece, function(column, row)
    if row <= Board.VISIBLE then hidden = false end
    if self.rows[row] then self.rows[row][column] = self.piece.kind end
  end)
  self.piece = nil
  self.may_hold = true
  local full = {}
  for row = Board.HEIGHT, 1, -1 do
    local count = 0
    for column = 1, Board.WIDTH do
      if self.rows[row][column] then count = count + 1 end
    end
    if count == Board.WIDTH then table.insert(full, row) end
  end
  if hidden then
    self.is_over = true
  elseif #full == 0 then
    self:spawn()
  end
  return full
end

function Board:clear(full)
  for _, row in ipairs(full) do
    table.remove(self.rows, row)
    table.insert(self.rows, {})
  end
  self.score = self.score + (POINTS[#full] or 0) * self.level
  self.lines = self.lines + #full
  self.level = math.max(self.level, self.lines // 10 + 1)
  self:spawn()
end

return Board
