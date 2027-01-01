-- Plays Tetris: input, time, sounds and pictures. The rules are in board.lua.

local Board = require("scripts/board")

local COLORS = {
  I = Color.from_hex("#22d3ee"), O = Color.from_hex("#facc15"),
  T = Color.from_hex("#a855f7"), S = Color.from_hex("#4ade80"),
  Z = Color.from_hex("#f43f5e"), J = Color.from_hex("#3b82f6"),
  L = Color.from_hex("#fb923c"),
}
local FLASH_SECONDS = 0.28
local LOCK_SECONDS = 0.5
local MAX_LOCK_RESETS = 15
local SOFT_DROP_SECONDS = 0.04

local Game = {
  properties = {
    repeat_delay = { type = "float", default = 0.17,
                     doc = "Seconds until a held direction repeats." },
    repeat_rate = { type = "float", default = 0.045,
                    doc = "Seconds between the steps after that." },
  },
}

-- The speed of the official rules: about a row per second at first.
local function fall_seconds(level)
  local n = math.min(level, 20) - 1
  return (0.8 - n * 0.007) ^ n
end

-- `count` blocks that can be shown anywhere.
local function make_blocks(count, parent, prefab)
  local blocks = { shown = {} }
  for i = 1, count do
    local entity = Scene.spawn(prefab, { parent = parent })
    entity.MeshRenderer.visible = false
    blocks[i] = entity
  end
  return blocks
end

-- Shows a block in a color, or hides it without one. Most stay as they are from
-- one frame to the next, and then there is nothing to do.
local function paint(blocks, i, color, glow)
  glow = glow or 0.25
  local look = color and color:to_hex() .. glow or ""
  if blocks.shown[i] == look then return end
  blocks.shown[i] = look
  local renderer = blocks[i].MeshRenderer
  renderer.visible = color ~= nil
  if color then
    renderer.overrides = { {
      base_color = color,
      emissive = Vec3(color.r, color.g, color.b),
      emissive_strength = glow,
    } }
  end
end

function Game:on_start()
  local stage = self.entity
  self.cells = {}
  for row = 1, Board.VISIBLE do
    self.cells[row] = make_blocks(Board.WIDTH, stage, "prefabs/block")
    for column, entity in ipairs(self.cells[row]) do
      entity.Transform.position = Vec3(column, row, 0)
    end
  end
  self.falling = make_blocks(4, stage, "prefabs/block")
  self.ghost = make_blocks(4, stage, "prefabs/ghost")
  self.next = make_blocks(12, stage, "prefabs/block")
  self.kept = make_blocks(4, stage, "prefabs/block")
  self.texts = {}
  for _, name in ipairs({ "score", "best", "level", "lines", "title", "hint" }) do
    self.texts[name] = Scene.find(name .. "_text").UiText
  end
  self.shade = Scene.find("shade").UiImage
  self.best = Save.get("best", 0)
  self:restart()
end

-- `first` are the kinds of the first pieces, for tests.
function Game:restart(first)
  self.board = Board.new(first)
  self.is_paused = false
  self.flash = nil
  self.fall_time = 0
  self.lock_time = 0
  self.lock_resets = 0
  self.held_time = 0
  self.direction = 0
  self:draw()
end

-- After a move that worked: a piece that rests gets more time.
function Game:touched()
  if self.lock_time > 0 and self.lock_resets < MAX_LOCK_RESETS then
    self.lock_time = 0
    self.lock_resets = self.lock_resets + 1
  end
end

function Game:piece_changed()
  self.fall_time = 0
  self.lock_time = 0
  self.lock_resets = 0
end

function Game:lock()
  local full = self.board:lock()
  self:piece_changed()
  if #full > 0 then
    self.flash = { rows = full, time = 0 }
    Audio.play("audio/clear", { pitch = 0.9 + 0.1 * #full })
  else
    Audio.play("audio/lock")
  end
  self:check_over()
end

function Game:check_over()
  if not self.board.is_over then return end
  Audio.play("audio/over")
  if self.board.score > self.best then
    self.best = self.board.score
    Save.set("best", self.best)
  end
end

function Game:steer(delta)
  local board = self.board
  local direction = 0
  if Input.is_down("left") then direction = direction - 1 end
  if Input.is_down("right") then direction = direction + 1 end
  local steps = 0
  if Input.is_pressed("left") then steps = steps - 1 end
  if Input.is_pressed("right") then steps = steps + 1 end
  if direction ~= self.direction then
    self.direction = direction
    self.held_time = 0
  elseif direction ~= 0 then
    self.held_time = self.held_time + delta
    while self.held_time >= self.repeat_delay do
      self.held_time = self.held_time - self.repeat_rate
      steps = steps + direction
    end
  end
  for _ = 1, math.abs(steps) do
    if board:move(steps > 0 and 1 or -1, 0) then
      self:touched()
      Audio.play("audio/move")
    end
  end
  for action, turn in pairs({ rotate = 1, rotate_back = -1 }) do
    if Input.is_pressed(action) and board:rotate(turn) then
      self:touched()
      Audio.play("audio/rotate")
    end
  end
  if Input.is_pressed("hold") and board:hold() then
    self:piece_changed()
    Audio.play("audio/rotate", { pitch = 0.7 })
    self:check_over()
  end
end

function Game:fall(delta)
  local board = self.board
  if Input.is_pressed("drop") then
    board:hard_drop()
    self:lock()
    return
  end
  local is_soft = Input.is_down("down")
  local seconds = fall_seconds(board.level)
  if is_soft then seconds = math.min(seconds, SOFT_DROP_SECONDS) end
  if board:is_resting() then
    self.fall_time = 0
    self.lock_time = self.lock_time + delta
    if self.lock_time >= LOCK_SECONDS then self:lock() end
    return
  end
  self.fall_time = self.fall_time + delta
  while self.fall_time >= seconds and not board:is_resting() do
    self.fall_time = self.fall_time - seconds
    if is_soft then board:soft_drop() else board:move(0, -1) end
    self.lock_time = 0
  end
end

function Game:on_fixed_update(delta)
  local board = self.board
  if Input.is_pressed("restart") and (board.is_over or self.is_paused) then
    self:restart()
    return
  end
  if board.is_over then return end
  if Input.is_pressed("pause") then self.is_paused = not self.is_paused end
  if self.is_paused then
    self:draw()
    return
  end
  if self.flash then
    self.flash.time = self.flash.time + delta
    if self.flash.time >= FLASH_SECONDS then
      board:clear(self.flash.rows)
      self.flash = nil
      self:check_over()
    end
  else
    self:steer(delta)
    if not board.is_over then self:fall(delta) end
  end
  self:draw()
end

local function draw_piece(blocks, first, piece, color, glow)
  local i = first
  Board.each_cell(piece, function(column, row)
    blocks[i].Transform.position = Vec3(column, row, 0)
    paint(blocks, i, row <= Board.VISIBLE and color or nil, glow)
    i = i + 1
  end)
end

-- In the middle of a place beside the board.
local function draw_preview(blocks, first, kind, x, y)
  local cells = kind and Board.CELLS[kind][1]
  local left, right, low, high = 9, -9, 9, -9
  for _, cell in ipairs(cells or {}) do
    left, right = math.min(left, cell[1]), math.max(right, cell[1])
    low, high = math.min(low, cell[2]), math.max(high, cell[2])
  end
  for i = 1, 4 do
    local block = blocks[first + i - 1]
    paint(blocks, first + i - 1, kind and COLORS[kind])
    if kind then
      block.Transform.scale = Vec3.one * 0.8
      block.Transform.position =
          Vec3(x + (cells[i][1] - (left + right) / 2) * 0.8,
               y + (cells[i][2] - (low + high) / 2) * 0.8, 0)
    end
  end
end

function Game:draw()
  local board = self.board
  local flashing = {}
  if self.flash then
    for _, row in ipairs(self.flash.rows) do flashing[row] = true end
  end
  for row = 1, Board.VISIBLE do
    local cells = self.cells[row]
    for column = 1, Board.WIDTH do
      local kind = board.rows[row][column]
      local color = kind and COLORS[kind]
      if flashing[row] then
        local t = self.flash.time / FLASH_SECONDS
        paint(cells, column, color:lerp(Color.white, 1 - t), 3 * (1 - t))
        cells[column].Transform.scale = Vec3.one * (1 - t * 0.9)
      elseif kind then
        cells[column].Transform.scale = Vec3.one
        paint(cells, column, color, board.is_over and 0.02 or nil)
      else
        paint(cells, column)
      end
    end
  end
  if board.piece then
    local color = COLORS[board.piece.kind]
    draw_piece(self.ghost, 1, board:ghost(),
               Color(color.r, color.g, color.b, 0.22), 0.1)
    draw_piece(self.falling, 1, board.piece, color, 0.4)
  else
    for i = 1, 4 do
      paint(self.falling, i)
      paint(self.ghost, i)
    end
  end
  for i = 1, 3 do
    draw_preview(self.next, 4 * i - 3, board.queue[i], 14.2, 20.2 - 3 * i)
  end
  draw_preview(self.kept, 1, board.held, -3.2, 17.2)

  self.texts.score.text = tostring(board.score)
  self.texts.best.text = tostring(math.max(self.best, board.score))
  self.texts.level.text = tostring(board.level)
  self.texts.lines.text = tostring(board.lines)
  local title, hint = "", ""
  if board.is_over then
    title, hint = "GAME OVER", "Press Enter to play again"
  elseif self.is_paused then
    title, hint = "PAUSED", "P to go on, Enter to start again"
  end
  self.texts.title.text = title
  self.texts.hint.text = hint
  self.shade.color = Color(0, 0, 0, title == "" and 0 or 0.7)
end

return Game
