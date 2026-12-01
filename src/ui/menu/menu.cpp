#include <stdafx.hpp>
#include <render/presentation.hpp>
#include <platform/windows/input.hpp>
#include <scripting/runtime.hpp>
#include <config/first_run.hpp>
#include <game/input/bindings.hpp>
#include <config/hotkeys.hpp>
#include <config/settings.hpp>
#include <features/visuals/visuals.hpp>
#include <features/visuals/hitsound.hpp>
#include <features/chams/preview.hpp>
#include <features/chams/renderer.hpp>
#include <render/text/localization.hpp>
#include <ui/menu/menu.hpp>
#include <ui/overlay/input.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <ui/menu/internal.hpp>
#include <ui/overlay/overlay.hpp>

namespace ui
{
using namespace ui::menu::detail;

bool menu_t::initialize(HWND hwnd)
{
    m_hwnd = hwnd;
    return true;
}

void menu_t::map_pointer_to_layout(float& x, float& y, const float display_width,
                                   const float display_height) const noexcept
{
    if (!is_open())
        return;
    const auto scale = current_menu_scale(display_width, display_height);
    if (std::abs(scale - 1.0f) < 0.0001f)
        return;
    const auto origin = menu_transform_origin(display_width, display_height);
    x = origin.x + (x - origin.x) / scale;
    y = origin.y + (y - origin.y) / scale;
}

void menu_t::map_pointer_to_screen(float& x, float& y, const float display_width,
                                   const float display_height) const noexcept
{
    if (!is_open())
        return;
    const auto scale = current_menu_scale(display_width, display_height);
    if (std::abs(scale - 1.0f) < 0.0001f)
        return;
    const auto origin = menu_transform_origin(display_width, display_height);
    x = origin.x + (x - origin.x) * scale;
    y = origin.y + (y - origin.y) * scale;
}

void menu_t::reset_content_animation()
{
    m_content_animation = 0.0f;
}

void menu_t::poll_hotkey()
{
    const bool guide_wanted = config::first_run::pending();
    if (!guide_wanted)
        m_guide_open_pending = false;
    else if (!m_guide_visible.load(std::memory_order_relaxed) && !m_open.load(std::memory_order_relaxed))
        m_guide_open_pending = true;

    const auto menu_key = config::lifecycle_keys().menu;
    const bool hotkey_is_down = (::GetAsyncKeyState(menu_key) & 0x8000) != 0;
    const bool guide_modal = guide_wanted && m_guide_visible.load(std::memory_order_relaxed);
    if (hotkey_is_down && !m_menu_hotkey_was_down && !guide_modal)
    {
        if (m_open.load(std::memory_order_relaxed))
        {
            m_open.store(false, std::memory_order_release);
            m_open_pending = false;
        }
        else
            m_open_pending = !m_open_pending;
    }
    m_menu_hotkey_was_down = hotkey_is_down;

    const bool open_menu = m_open_pending && !m_open.load(std::memory_order_relaxed);
    if (!open_menu && !m_guide_open_pending)
        return;

    std::vector<std::uint16_t> movement_keys{};
    constexpr std::array movement_actions{
        game::input_action::forward,
        game::input_action::back,
        game::input_action::left,
        game::input_action::right,
    };
    for (const auto action : movement_actions)
    {
        for (const auto& binding : game::input_bindings().candidates(action))
        {
            if (binding.device == game::input_device::keyboard && binding.virtual_key &&
                std::ranges::find(movement_keys, binding.virtual_key) == movement_keys.end())
            {
                movement_keys.push_back(binding.virtual_key);
            }
        }
    }
    if (std::ranges::any_of(movement_keys, [](const std::uint16_t key)
                            { return platform::windows::bound_input().physical_key_down(key); }))
    {
        return;
    }

    if (open_menu)
        m_open.store(true, std::memory_order_release);
    if (m_guide_open_pending)
    {
        m_guide_front_pending = true;
        m_guide_open_pending = false;
        m_guide_visible.store(true, std::memory_order_release);
    }
    std::vector<platform::windows::input_gateway::key_transition> releases{};
    releases.reserve(movement_keys.size());
    for (const auto key : movement_keys)
        releases.push_back({key, false});
    for (std::size_t offset = 0; offset < releases.size(); offset += 8)
        platform::windows::bound_input().keys(
            std::span{releases}.subspan(offset, std::min<std::size_t>(8, releases.size() - offset)));
    platform::windows::bound_input().clear_movement_gates();
    m_open_pending = false;
    g_toggle_animations.clear();
    reset_content_animation();
}

void menu_t::draw()
{
    if (config::first_run::pending() && m_open.load(std::memory_order_acquire) &&
        !m_guide_visible.load(std::memory_order_acquire))
    {
        m_guide_front_pending = true;
        m_guide_visible.store(true, std::memory_order_release);
    }
    const bool menu_open = m_open.load(std::memory_order_acquire);
    const bool guide_visible = m_guide_visible.load(std::memory_order_acquire);
    if (!menu_open && !guide_visible)
    {
        return;
    }
    synchronize_menu_palette();

    const auto display = ImGui::GetIO().DisplaySize;
    const auto menu_scale = current_menu_scale(display.x, display.y);
    const auto transform_origin = menu_transform_origin(display.x, display.y);
    const menu_render_scope render_scope{display, transform_origin, menu_scale};
    if (menu_open)
    {
        const auto initial_position = initial_menu_layout_position(display.x, display.y);
        ImGui::SetNextWindowPos(initial_position, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize({k_menu_width, k_menu_height}, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 10.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, k_text_main);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4{0, 0, 0, 0});
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, k_border_light);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, k_text_muted);
        ImGui::Begin("##NOVA_native_menu", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoBackground |
                         ImGuiWindowFlags_NoSavedSettings);

        const auto min = ImGui::GetWindowPos();
        const auto max = ImVec2{min.x + k_menu_width, min.y + k_menu_height};
        g_menu_min = min;
        g_menu_max = max;
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRectFullScreen();
        soft_shadow(draw, min, max, 18.0f, {0.0f, 14.0f}, 34.0f, {0, 0, 0, 1}, 1.0f);
        draw->PopClipRect();
        draw->AddRectFilled(min, max, packed(k_bg_base), 18.0f);
        draw->AddRect(min, max, packed(k_border), 18.0f);
        draw->AddLine({min.x + 20.0f, min.y + 1.0f}, {max.x - 20.0f, min.y + 1.0f}, IM_COL32(255, 255, 255, 20));

        push_menu_font(render::fonts().menu_regular_12);
        draw_sidebar();
        draw_content();
        ImGui::PopFont();

        ImGui::End();

        push_menu_font(render::fonts().menu_regular_12);
        draw_visual_editor();
        ImGui::PopFont();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(5);
    }

    if (guide_visible)
    {
        push_menu_font(render::fonts().menu_regular_12);
        draw_guide();
        ImGui::PopFont();
    }
    scale_menu_draw_lists(transform_origin, menu_scale);
}

void menu_t::draw_sidebar()
{
    const auto min = ImGui::GetWindowPos();
    const auto max = ImVec2{min.x + k_menu_width, min.y + 84.0f};
    auto* draw = ImGui::GetWindowDrawList();

    draw->AddRectFilled(min, max, IM_COL32(0, 0, 0, 30));
    draw->AddRectFilledMultiColor({min.x, max.y - 36.0f}, {max.x, max.y}, IM_COL32(0, 0, 0, 0),
                                  IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 24), IM_COL32(0, 0, 0, 24));
    draw->AddLine({min.x + 20.0f, max.y - 1.0f}, {max.x - 20.0f, max.y - 1.0f}, packed(k_border));

    const auto* brand = render::fonts().menu_brand_30;
    if (brand && brand->im_font)
    {
        constexpr auto text = std::string_view{"NOVA"};
        const auto brand_size = brand->font_size * 1.2f;
        auto x = min.x + 28.0f;
        for (const auto c : text)
        {
            draw->AddText(brand->im_font, brand_size, {x, min.y + 22.0f}, IM_COL32_WHITE, &c, &c + 1);
            x += brand->im_font->CalcTextSizeA(brand_size, FLT_MAX, 0.0f, &c, &c + 1).x + 2.5f;
        }
        const ImVec2 chip_min{x + 8.0f, min.y + 42.0f};
        const ImVec2 chip_max{chip_min.x + 44.0f, chip_min.y + 18.0f};
        draw->AddRectFilled(chip_min, chip_max, packed(ImVec4{k_accent.x, k_accent.y, k_accent.z, 0.16f}), 5.0f);
        draw->AddText({chip_min.x + 8.0f, chip_min.y + 3.0f}, packed(k_accent), "0.1.0");
    }

    static constexpr const char* labels[]{"Aimbot", "Triggerbot", "Visuals", "Misc"};
    ImGui::SetCursorPos({200.0f, 22.0f});
    for (int i = 0; i < 4; ++i)
    {
        ImGui::PushID(i);
        const auto active = m_page == i;
        if (nav_button(labels[i], active, i) && !active)
        {
            m_page = i;
            reset_content_animation();
        }
        ImGui::PopID();
        if (i != 3)
            ImGui::SameLine(0.0f, 8.0f);
    }

    static constexpr const char* codes[]{"EN", "FR", "RU"};
    ImGui::SetCursorPos({k_menu_width - 188.0f, 27.0f});
    for (int i = 0; i < 3; ++i)
    {
        ImGui::PushID(100 + i);
        ImGui::InvisibleButton(codes[i], {48.0f, 30.0f});
        pointer_cursor_if_hovered();
        const auto item_id = ImGui::GetItemID();
        const auto active = config::general_settings.language == i;
        const auto active_t = animate_selection(item_id, active);
        const auto hover_t = animate_state(g_hover_animations, item_id, ImGui::IsItemHovered());
        const auto item_min = ImGui::GetItemRectMin();
        const auto item_max = ImGui::GetItemRectMax();
        const auto background = mix(mix(k_bg_card, k_bg_hover, hover_t), k_accent, active_t);
        draw->AddRectFilled(item_min, item_max, packed(background), 8.0f);
        if (active_t < 0.99f)
            draw->AddRect(item_min, item_max, packed(k_border), 8.0f);
        const auto code_size = ImGui::CalcTextSize(codes[i]);
        draw->AddText({item_min.x + (48.0f - code_size.x) * 0.5f, item_min.y + (30.0f - code_size.y) * 0.5f},
                      packed(mix(k_text_muted, ImVec4{1, 1, 1, 1}, active_t)), codes[i]);
        if (ImGui::IsItemClicked() && !active)
            config::general_settings.language = i;
        ImGui::PopID();
        if (i != 2)
            ImGui::SameLine(0.0f, 8.0f);
    }
}

void menu_t::draw_content()
{
    ImGui::SetCursorPos({0.0f, 84.0f});
    ImGui::BeginChild("##content", {k_menu_width, k_menu_height - 84.0f}, false, ImGuiWindowFlags_NoScrollbar);
    m_content_animation = std::min(1.0f, m_content_animation + ImGui::GetIO().DeltaTime / 0.14f);

    if (m_page == 0)
        draw_aimbot();
    else if (m_page == 1)
        draw_triggerbot();
    else if (m_page == 2)
        draw_visuals();
    else
        draw_misc();

    ImGui::EndChild();
}
}