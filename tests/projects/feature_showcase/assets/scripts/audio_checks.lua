local area = require("scripts.area")
local checks = require("scripts.checks")

return area.new(function()
  local radio = Scene.find("radio").AudioSource
  checks.is("AudioSource:is_playing", not radio:is_playing())
  radio:play()
  checks.is("AudioSource:play", radio:is_playing())
  radio:pause()
  checks.is("AudioSource:pause", not radio:is_playing())
  radio:play()
  checks.is("AudioSource:play", radio:is_playing())
  radio:stop()
  checks.is("AudioSource:stop", not radio:is_playing())

  -- Each format, at another place around the listener.
  local formats = { "audio/tone.wav", "audio/tone.ogg", "audio/tone.flac",
                    "audio/tone.mp3", "audio/chime" }
  for i, path in ipairs(formats) do
    local place = Quat.from_euler(0, 90 * i, 0) * Vec3(0, 0, -3)
    Audio.play(path, { position = place, volume = 0.8, pitch = 0.5 + i / 4,
                       min_distance = 2, max_distance = 30 })
    checks.fails("Audio.play", function()
      Audio.play(path, { volum = 1 })
    end, "volume")
    local finish = Time.now() + 0.6
    area.wait_until(function() return Time.now() > finish end, "a sound")
  end

  -- The test looks at the volume and the number of sounds.
  Audio.play("audio/tone.wav", { bus = "music", loop = true })
  Audio.set_bus_volume("music", 0.25)
  area.frame()
  Audio.set_bus_volume("music", 1)
  radio:play()
  Audio.stop_all()
  checks.is("Audio.stop_all", not radio:is_playing())
end)
