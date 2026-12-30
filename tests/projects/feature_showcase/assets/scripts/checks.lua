-- Counts what works. Every function, property, constant and callback that
-- scripts can use has a check with its name, as in docs/reference/lua.md.
--
-- Results go to the log, where the test reads them, and to the entity "status"
-- of the scene, for people.
local checks = { passed = 0, failed = {}, prompt = nil, running = 0 }

local function show()
  local status = Scene.find("status")
  if not status then return end
  local lines = { checks.passed .. " passed, " .. #checks.failed .. " failed" }
  for i = 1, math.min(#checks.failed, 10) do
    lines[#lines + 1] = "FAILED: " .. checks.failed[i]
  end
  if checks.prompt then
    lines[#lines + 1] = checks.prompt
  elseif checks.running == 0 then
    lines[#lines + 1] = "Done. Escape goes back."
  end
  status.UiText.text = table.concat(lines, "\n")
  status.UiText.color = #checks.failed > 0 and Color.red or Color.white
end

function checks.is(name, ok, detail)
  if ok then
    checks.passed = checks.passed + 1
    Log.info("PASS " .. name)
  else
    local text = name .. (detail and " (" .. detail .. ")" or "")
    checks.failed[#checks.failed + 1] = text
    Log.error("FAIL " .. text)
  end
  show()
end

function checks.equal(name, actual, expected)
  checks.is(name, actual == expected,
            "got " .. tostring(actual) .. ", expected " .. tostring(expected))
end

-- For numbers and vectors.
function checks.near(name, actual, expected, tolerance)
  local difference = actual - expected
  local size = type(difference) == "number" and math.abs(difference)
                   or difference:length()
  checks.is(name, size <= (tolerance or 0.001),
            "got " .. tostring(actual) .. ", expected " .. tostring(expected))
end

-- `call` must raise an error that contains `text`.
function checks.fails(name, call, text)
  local ok, message = pcall(call)
  checks.is(name, not ok and tostring(message):find(text, 1, true) ~= nil,
            "got " .. tostring(message))
end

-- Tells the player what to do. The test does it too.
function checks.ask(prompt)
  checks.prompt = prompt
  if prompt then Log.info("ASK " .. prompt) end
  show()
end

function checks.start()
  checks.running = checks.running + 1
end

function checks.finish()
  checks.running = checks.running - 1
  if checks.running == 0 then Log.info("DONE " .. Scene.current()) end
  show()
end

return checks
