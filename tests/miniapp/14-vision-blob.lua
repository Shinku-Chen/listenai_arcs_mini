-- @lua_api 6
local camera_id, blob_id, vision_id
local function show(s)
  screen.begin(0x101820); screen.text("VISION " .. tostring(s), 4, 4, 0xffffff); screen.present()
end
function on_start() show("press: capture -> vision") end
function on_tick(_) end
function on_button_click(_)
  if camera_id or vision_id then show("waiting"); return end
  if blob_id then
    vision_id = vision.describe(blob_id)
    show("vision " .. tostring(vision_id)); return
  end
  camera_id = camera.capture({mode="manual"}); show("capture " .. camera_id)
end
function on_camera_result(id, r)
  if id ~= camera_id then return end; camera_id = nil
  if r.error then show("camera error " .. r.error.code); return end
  blob_id = r.blob
  vision_id = vision.describe(blob_id)
  show("vision " .. tostring(vision_id))
end
function on_vision_result(id, r)
  if id ~= vision_id then return end; vision_id = nil
  if r.error then
    show("error " .. r.error.code)
  else
    -- screen.text has a short payload limit; keep the acceptance UI from
    -- throwing when the cloud returns a long description.
    local text = tostring(r.text or "")
    if #text > 36 then text = string.sub(text, 1, 36) .. "..." end
    show("text " .. text)
  end
  if blob_id then blob.release(blob_id); blob_id = nil end
end
