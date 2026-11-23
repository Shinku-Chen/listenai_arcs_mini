-- @lua_api 6
-- STORY 859: per-app persistent storage and storage:// image source.
local state = "正在检查存档"
local image_id

local function draw()
  screen.begin(0x101820)
  screen.text("859 存储验收", 12, 10, 0xffffff)
  screen.text(state, 12, 36, 0xd0d7de, {width = 216})
  if image_id then
    screen.image(image_id, 8, 86, 224, 130, {fit = "crop"})
  end
  screen.present()
end

function on_start()
  local saved = storage.load()
  local count = saved and saved.launches or 0
  local ok, reason = storage.save({launches = count + 1, marker = "story-859"})
  if ok then
    local check = storage.load()
    if check and check.marker == "story-859" then
      state = "KV 存档读写成功，尝试 storage:// JPG"
    else
      state = "KV 写入成功但回读失败"
    end
  else
    state = "KV 写入失败: " .. tostring(reason)
  end
  draw()
end

function on_button_click(id)
  if id ~= "function" or image_id then return end
  request_id = image.load("storage://acceptance.jpg")
  if not request_id then state = "storage:// 请求未创建"; draw() end
end

function on_image_result(id, result)
  state = "storage:// 已收到图片结果"
end

function on_tick(dt_ms)
  draw()
end

function on_exit()
  if image_id then image.release(image_id); image_id = nil end
end
