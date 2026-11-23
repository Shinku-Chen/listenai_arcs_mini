-- @lua_api 6
-- Status bar and application window metrics.
-- The ADB debug loader recognizes the first-line API 6 marker.

assert(app.api_version >= 6, "STATUS: API 6 required")
assert(app.status_bar_height > 0, "STATUS: status bar must be visible by default")
assert(app.window_width == app.width, "STATUS: window width mismatch")
assert(app.window_height == app.height - app.status_bar_height,
       "STATUS: window height mismatch")
assert(app.window.width == app.window_width and app.window.height == app.window_height,
       "STATUS: window table mismatch")

local hidden = false

local function draw()
  screen.begin(0x102030)
  screen.text(hidden and "hidden" or "visible", 8, 8, 0xffffff)
  screen.text(string.format("%dx%d", app.window_width, app.window_height),
              8, 32, 0xffffff)
  screen.present()
end

function on_start()
  draw()
end

function on_button_click()
  if not hidden then
    screen.hide_status_bar()
    hidden = true
    assert(app.status_bar_height == 0, "STATUS: hide did not update height")
    assert(app.window_height == app.height, "STATUS: hide did not expand window")
    draw()
  end
end
