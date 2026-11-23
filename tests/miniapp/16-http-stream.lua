-- @lua_api 6
local upload_id
local function show(s)
  screen.begin(0x101820); screen.text("HTTP " .. tostring(s), 4, 4, 0xffffff); screen.present()
end
function on_start() show("press: open httpbin upload") end
function on_tick(_) end
function on_button_click(_)
  if upload_id then show("busy " .. upload_id); return end
  upload_id = http.open({url="http://httpbingo.org/post", method="POST", headers={ ["Content-Type"]="application/octet-stream" }})
  show("open " .. tostring(upload_id))
end
function on_http_upload_event(id, e)
  if id ~= upload_id then return end
  if e.state == "ready" then
    local ok = http.write(id, "api6-stream-test"); if ok then ok = http.finish(id) end
    show(ok and "finished" or "write/finish failed")
  end
end
function on_http_response(id, r)
  if id ~= upload_id then return end; upload_id = nil
  if r.error then show("error " .. r.error.code) else show("status " .. r.status .. " bytes " .. #r.body) end
end
