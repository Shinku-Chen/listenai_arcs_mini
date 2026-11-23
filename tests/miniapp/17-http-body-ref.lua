-- @lua_api 6
local camera_id, blob_id, request_id
local function show(s)
  screen.begin(0x101820); screen.text("BODY " .. tostring(s), 4, 4, 0xffffff); screen.present()
end
function on_start() show("press: capture -> POST blob") end
function on_tick(_) end
function on_button_click(_)
  if camera_id or request_id then show("busy"); return end
  if blob_id then show("blob " .. tostring(blob_id)); return end
  camera_id = camera.capture({mode="manual"})
  show("capture " .. tostring(camera_id))
end
function on_camera_result(id, r)
  if id ~= camera_id then return end
  camera_id = nil
  if r.error then show("camera error " .. r.error.code); return end
  blob_id = r.blob
  show("blob " .. tostring(blob_id))
  request_id = http.request({
    url="http://httpbingo.org/status/200", method="POST",
    headers={ ["Content-Type"]="image/jpeg" }, body_ref=blob_id,
    max_response_bytes=256
  })
  show("request " .. tostring(request_id))
end
function on_http_response(id, r)
  if id ~= request_id then return end
  request_id = nil
  if r.error then show("error " .. r.error.code)
  else show("status " .. r.status .. " " .. #r.body) end
  if blob_id then blob.release(blob_id); blob_id=nil end
end
