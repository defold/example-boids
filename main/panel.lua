-- Copyright 2020-2026 The Defold Foundation
-- Copyright 2014-2020 King
-- Copyright 2009-2014 Ragnar Svensson, Christian Murray
-- Licensed under the Defold License version 1.0 (the "License"); you may not use
-- this file except in compliance with the License.
--
-- You may obtain a copy of the License, together with FAQs at
-- https://www.defold.com/license
--
-- Unless required by applicable law or agreed to in writing, software distributed
-- under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
-- CONDITIONS OF ANY KIND, either express or implied. See the License for the
-- specific language governing permissions and limitations under the License.

local M = {}

local scale = 1
local WIDTH = 344
local LABEL_WIDTH = 142
local SLIDERS = {
	{ "fish_size", "Fish size (x)", 0.5, 4, 2 },
	{ "speed", "Speed", 0, 50, 1 },
	{ "cell_size", "Cell size", 2, 20, 1 },
	{ "separation_radius", "Separation radius", 0.1, 2.5, 1 },
	{ "alignment", "Alignment", 0, 4, 2 },
	{ "separation", "Separation", 0, 4, 2 },
	{ "cohesion", "Cohesion", 0, 4, 2 },
	{ "attraction", "Target", 0, 4, 2 },
	{ "gold_radius", "Gold radius", 0, 60, 1 },
	{ "silver_radius", "Silver radius", 0, 60, 1 },
}

function M.init(self)
	-- The renderer and mouse coordinates use framebuffer pixels.
	local w, h = window.get_size()
	scale = math.max(1, math.min(window.get_display_scale(), w / 1100, h / 650))
	imgui.set_ini_filename(nil)
	imgui.set_global_font_scale(scale)
	imgui.scale_all_sizes(scale)
	self.padding = vmath.vector3(14, 12, 0) * scale
	self.spacing = vmath.vector3(8, 6, 0) * scale
	self.frame_padding = vmath.vector3(6, 4, 0) * scale
	self.settings = boids.get_settings()
	self.defaults = boids.get_settings()
	self.default_count = self.count
	self.default_cohesion = self.cohesion
	imgui.set_style_color(imgui.ImGuiCol_WindowBg, 0.02, 0.09, 0.12, 0.96)
	imgui.set_style_color(imgui.ImGuiCol_TitleBg, 0.04, 0.21, 0.26, 1)
	imgui.set_style_color(imgui.ImGuiCol_TitleBgActive, 0.05, 0.31, 0.36, 1)
	imgui.set_style_color(imgui.ImGuiCol_FrameBg, 0.07, 0.19, 0.23, 1)
	imgui.set_style_color(imgui.ImGuiCol_FrameBgHovered, 0.1, 0.3, 0.35, 1)
	imgui.set_style_color(imgui.ImGuiCol_FrameBgActive, 0.12, 0.36, 0.4, 1)
	imgui.set_style_color(imgui.ImGuiCol_Button, 0.07, 0.27, 0.32, 1)
	imgui.set_style_color(imgui.ImGuiCol_ButtonHovered, 0.08, 0.39, 0.44, 1)
	imgui.set_style_color(imgui.ImGuiCol_ButtonActive, 0.1, 0.47, 0.51, 1)
	imgui.set_style_color(imgui.ImGuiCol_CheckMark, 0.36, 0.94, 0.87, 1)
	imgui.set_style_color(imgui.ImGuiCol_SliderGrab, 0.06, 0.54, 0.54, 1)
	imgui.set_style_color(imgui.ImGuiCol_SliderGrabActive, 0.79, 0.44, 0.06, 1)
end

-- Keep ownership of a drag until release, even when it leaves the window.
function M.pointer(self, action_id, action)
	local _, height = window.get_size()
	local x, y = action.screen_x, height - action.screen_y
	imgui.set_mouse_pos(x, y)
	local over = self.panel_x and x >= self.panel_x and x < self.panel_x + self.panel_w
		and y >= self.panel_y and y < self.panel_y + self.panel_h
	if action_id == hash("orbit") then
		if action.pressed then
			self.panel_drag = not self.hidden and (over or imgui.want_mouse_input())
			imgui.set_mouse_button(imgui.MOUSEBUTTON_LEFT, self.panel_drag and 1 or 0)
		elseif action.released then
			imgui.set_mouse_button(imgui.MOUSEBUTTON_LEFT, 0)
			self.panel_drag = false
		end
	elseif not self.hidden and over then
		if action_id == hash("zoom_in") then imgui.set_mouse_wheel(action.value) end
		if action_id == hash("zoom_out") then imgui.set_mouse_wheel(-action.value) end
	end
	return self.panel_drag or (not self.hidden and over and not self.dragging)
end

local function number(n)
	return (tostring(n):gsub("^(%d+)(%d%d%d)$", "%1,%2"))
end

local function heading(title)
	imgui.separator()
	imgui.text_colored(title, 0.51, 0.83, 0.86, 1)
end

local function slider(key, label, value, low, high, decimals)
	imgui.text(label)
	imgui.same_line(LABEL_WIDTH * scale)
	imgui.set_next_item_width(-1)
	return imgui.slider_float("##" .. key, value, low, high, decimals)
end

local function controls(self, handle_input)
	if imgui.button(self.paused and "Resume" or "Pause", 100 * scale, 25 * scale) then
		handle_input(self, hash("pause"), { pressed = true })
	end
	imgui.same_line()
	if imgui.button("Reset", 100 * scale, 25 * scale) then
		handle_input(self, hash("reset"), { pressed = true })
	end
	imgui.same_line()
	if imgui.button("Defaults", 100 * scale, 25 * scale) then
		boids.set_settings(self.defaults)
		self.settings = boids.get_settings()
		if self.cohesion ~= self.default_cohesion then
			handle_input(self, hash("cohesion"), { pressed = true })
		end
		self.count = self.default_count
		self.repopulate = true
	end

	if self.workers > 0 then
		if imgui.checkbox("Threading  T", self.threaded) then
			handle_input(self, hash("threaded"), { pressed = true })
		end
		imgui.same_line(174 * scale)
	end
	if imgui.checkbox("Cohesion  C", self.cohesion) then
		handle_input(self, hash("cohesion"), { pressed = true })
	end

	heading("School")
	local changed, value = slider("count", "Fish per school", self.count, 0, 50000, 0)
	if changed then
		self.count = math.floor(value + 0.5)
		self.repopulate = true
	end

	local edited = false
	for _, s in ipairs(SLIDERS) do
		local key = s[1]
		if key == "alignment" then heading("Steering weights") end
		if key == "gold_radius" then heading("Shark avoidance") end
		if key ~= "cohesion" or self.cohesion then
			changed, value = slider(key, s[2], self.settings[key], s[3], s[4], s[5])
			if changed then
				self.settings[key] = value
				edited = true
			end
		end
	end
	if edited then boids.set_settings(self.settings) end
end

function M.draw(self, count, workers, handle_input)
	local w, h = window.get_size()
	imgui.set_display_size(w, h)
	if self.hidden or w == 0 or h == 0 then return end
	self.workers = workers
	imgui.push_style_var(imgui.STYLEVAR_WINDOWPADDING, self.padding)
	imgui.push_style_var(imgui.STYLEVAR_ITEMSPACING, self.spacing)
	imgui.push_style_var(imgui.STYLEVAR_FRAMEPADDING, self.frame_padding)
	imgui.push_style_var(imgui.STYLEVAR_FRAMEROUNDING, 4 * scale)
	imgui.push_style_var(imgui.STYLEVAR_WINDOWROUNDING, 7 * scale)
	imgui.set_next_window_pos(20 * scale, 20 * scale, imgui.COND_ONCE)
	imgui.set_next_window_size(WIDTH * scale, math.min(h - 32 * scale, (self.cohesion and 616 or 589) * scale))
	local expanded = imgui.begin_window("Defold Boids", nil, imgui.WINDOWFLAGS_NORESIZE + imgui.WINDOWFLAGS_NOSAVEDSETTINGS)
	self.panel_x, self.panel_y = imgui.get_window_pos()
	self.panel_w, self.panel_h = imgui.get_window_size()
	if expanded then
		imgui.set_window_font_scale(1.35)
		imgui.text(number(count) .. " fish")
		imgui.set_window_font_scale(1)
		imgui.same_line(218 * scale)
		imgui.text(self.threaded and workers > 0 and workers .. " workers" or "Serial")
		imgui.text_colored("Gold   " .. number(count / 2), 1, 0.73, 0.26, 1)
		imgui.same_line(174 * scale)
		imgui.text_colored("Silver   " .. number(count / 2), 0.43, 0.85, 1, 1)
		imgui.separator()
		imgui.text("Simulation")
		imgui.same_line(128 * scale)
		imgui.text("Transforms")
		imgui.same_line(250 * scale)
		imgui.text("Frame")
		imgui.text(string.format("%.2f ms", self.sim_ms))
		imgui.same_line(128 * scale)
		imgui.text(string.format("%.2f ms", self.transform_ms))
		imgui.same_line(250 * scale)
		imgui.text(string.format("%.2f ms", self.frame_ms))
		controls(self, handle_input)
		imgui.separator()
		imgui.text_colored("Drag to orbit   /   Scroll to zoom", 0.63, 0.78, 0.81, 1)
		imgui.text_colored("Space  pause     H  hide     Esc  quit", 0.63, 0.78, 0.81, 1)
	end
	imgui.end_window()
	imgui.pop_style_var(5)
end

return M
