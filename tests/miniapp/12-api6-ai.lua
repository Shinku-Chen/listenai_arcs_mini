-- @lua_api 6
local camera_id, blob_id, vision_id
local record_id, asr_id
local status = "ready"

local function show(value)
    status = tostring(value)
    screen.begin(0x101820)
    screen.text("API6 " .. status, 4, 4, 0xffffff)
    screen.present()
end

function on_start()
    show("ready: click=camera, click again=record, click third=stop")
end

function on_tick(_) end

function on_button_click(_)
    if not camera_id and not blob_id and not record_id then
        camera_id = camera.capture({mode="manual"})
        show("camera submitted " .. tostring(camera_id))
    elseif blob_id and not vision_id then
        vision_id = vision.describe(blob_id)
        show("vision submitted " .. tostring(vision_id))
    elseif not record_id then
        asr_id = asr.open({interim_results=true, vad=false})
        record_id = record.start({chunk_ms=10})
        show("record submitted " .. tostring(record_id))
    else
        record.stop(record_id)
        show("record stopping")
    end
end

function on_camera_result(id, result)
    if id ~= camera_id then return end
    camera_id = nil
    if result.error then show("camera error " .. result.error.code); return end
    blob_id = result.blob
    local info = blob.info(blob_id)
    if not info then show("blob invalid"); return end
    show("blob " .. tostring(blob_id) .. " " .. tostring(info.size) .. "B")
end

function on_vision_result(id, result)
    if id ~= vision_id then return end
    vision_id = nil
    if result.error then show("vision error " .. result.error.code)
    else show("vision " .. result.text) end
    if blob_id then blob.release(blob_id); blob_id = nil end
end

function on_record_event(id, event)
    if id ~= record_id then return end
    if event.state == "recording" then show("recording")
    elseif event.state == "stopped" then
        record_id = nil
        if asr_id then asr.finish(asr_id) end
        show("record stopped")
    elseif event.state == "failed" then
        record_id = nil
        show("record error " .. tostring(event.error and event.error.code))
    end
end

function on_record_data(id, data, _)
    if id == record_id and asr_id then asr.write(asr_id, data) end
end

function on_asr_event(id, event)
    if id ~= asr_id then return end
    if event.type == "ready" then show("asr ready")
    elseif event.type == "partial" then show("asr partial " .. event.text)
    elseif event.type == "final" then show("asr final " .. event.text); asr_id = nil
    elseif event.type == "error" then show("asr error " .. event.error.code); asr_id = nil end
end
