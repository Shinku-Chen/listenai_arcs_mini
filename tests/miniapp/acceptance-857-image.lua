-- @lua_api 6
-- STORY 857: JPG image loading and fit/crop rendering.
local request_id
local image_id
local state = "按功能键开始加载 JPG"

local function draw()
  screen.begin(0x101820)
  screen.text("857 图片显示验收", 12, 10, 0xffffff)
  screen.text(state, 12, 34, 0xd0d7de, {width = 216})
  if image_id then
    screen.image(image_id, 8, 82, 224, 140, {fit = "fit"})
    screen.text("fit: 已显示", 12, 226, 0x80ff80)
  end
  screen.present()
end

function on_start()
  draw()
end

function on_button_click(id)
  if id ~= "function" or request_id then return end
  state = "正在加载远程 JPG..."
  draw()
  request_id = image.load("https://cdn.iflyos.cn/public/xiaoling/qr/c1c57893a632e4a0218a5e724a58c07f.jpg")
end

function on_image_result(id, result)
  if id ~= request_id then return end
  request_id = nil
  if result.error then
    state = "加载失败: " .. tostring(result.error.code)
  else
    image_id = result.image
    state = "加载成功，按键可退出"
  end
  draw()
end

function on_tick(dt_ms)
end

function on_exit()
  if image_id then image.release(image_id); image_id = nil end
end
