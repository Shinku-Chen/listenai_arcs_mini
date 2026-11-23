-- @lua_api 6
local request_id, blob_id
local function show(s)
  screen.begin(0x101820); screen.text("CAMERA " .. tostring(s), 4, 4, 0xffffff); screen.present()
end
function on_start() show("press: capture; press again: release") end
function on_tick(_) end
function on_button_click(_)
  if request_id then show("waiting " .. request_id); return end
  if blob_id then show(blob.release(blob_id) and "released" or "release failed"); blob_id = nil; return end
  request_id = camera.capture({mode="manual"}); show("capture " .. tostring(request_id))
end
function on_camera_result(id, r)
  if id ~= request_id then return end; request_id = nil
  if r.error then show("error " .. r.error.code); return end
  blob_id = r.blob; local i = blob.info(blob_id)
  show(i and ("blob " .. blob_id .. " " .. i.size .. "B") or "blob.info failed")
end
