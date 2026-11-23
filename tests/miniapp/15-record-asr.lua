-- @lua_api 6
local record_id, asr_id, chunk_count, pending
local function short_text(value)
  local text = tostring(value or "")
  if #text > 36 then text = string.sub(text, 1, 36) .. "..." end
  return text
end
local function show(s)
  screen.begin(0x101820); screen.text("ASR " .. tostring(s), 4, 4, 0xffffff); screen.present()
end
function on_start() show("press: start; press again: stop") end
function on_tick(_) end
function on_button_click(_)
  if not record_id and not asr_id then
    chunk_count = 0
    pending = {}
    asr_id = asr.open({interim_results=true, vad=false})
    record_id = record.start({chunk_ms=10})
    show("connecting")
  elseif record_id then record.stop(record_id); show("stopping " .. tostring(chunk_count)) end
end
function on_record_event(id, e)
  if id ~= record_id then return end
  if e.state == "recording" then show("say Chinese now")
  elseif e.state == "stopped" then record_id = nil; if asr_id then asr.finish(asr_id) end; show("waiting " .. tostring(chunk_count))
  elseif e.state == "failed" then record_id = nil; if asr_id then asr.cancel(asr_id); asr_id=nil end; show("record error " .. tostring(e.error and e.error.code)) end
end
function on_record_data(id, data, _)
  if id == record_id and asr_id then
    chunk_count = chunk_count + 1
    if not asr.write(asr_id, data) then
      pending[#pending + 1] = data
      if #pending > 16 then table.remove(pending, 1) end
    end
  end
end
function on_asr_event(id, e)
  if id ~= asr_id then return end
  if e.type == "ready" then
    for i = 1, #pending do asr.write(asr_id, pending[i]) end
    pending = {}
    show("ready; speak")
  elseif e.type == "partial" then show("partial " .. short_text(e.text))
  elseif e.type == "final" then show("final " .. short_text(e.text)); asr_id=nil
  elseif e.type == "error" then show("error " .. e.error.code); asr_id=nil end
end
