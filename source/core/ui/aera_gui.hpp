#pragma once

// 1:1 compatibility layer for Aera's ImGui GUI framework.
//
// Aera works in NDC (0..1) with centre-based rectangles and game-owned
// sprites/sounds. DeadOps works in pixels with top-left rectangles. The
// drawing:: shim below converts Aera coordinates into the DeadOps pixel space
// and routes textures/audio through replaceable hooks, so the ported classes
// keep Aera's behaviour without depending on GTA V natives.
//
// These option/config classes feed ImMMenu; the Aera draw composition is unused.

#include "menu.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <limits>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace deadops_ui {
namespace aera {

namespace math {
template <typename T>
inline bool are_numbers_equal(T a, T b) {
    return std::abs(a - b) <= std::numeric_limits<T>::epsilon();
}
inline std::string to_fixed(double n, int amount) {
    const double p = std::pow(10.0, amount);
    const double v = std::round(n * p) / p;
    std::ostringstream os;
    os << std::fixed << std::setprecision(amount) << v;
    return os.str();
}
inline std::string remove_zeros(std::string s) {
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}
} // namespace math

// ---- data.h


struct soundData {
    bool m_active{};
    std::string m_id;
    std::string m_set{"HUD_FRONTEND_DEFAULT_SOUNDSET"};
};

// Six named UI sounds (interface.h:168-175).
inline soundData g_openSound{true, "SELECT"};
inline soundData g_close{true, "BACK"};
inline soundData g_left{true, "NAV_LEFT_RIGHT"};
inline soundData g_right{true, "NAV_LEFT_RIGHT"};
inline soundData g_up{true, "NAV_UP_DOWN"};
inline soundData g_down{true, "NAV_UP_DOWN"};

// Replaceable audio sink. Default is a no-op until an ORBIS backend is bound.
inline void (*g_soundSink)(const soundData&) = nullptr;

namespace drawing {

namespace sounds {
inline void queue(const soundData& sound) {
    if (sound.m_active && g_soundSink) g_soundSink(sound);
}
} // namespace sounds

} // namespace drawing

// -------------------------------------------------------- element classes
class aeraOption : public baseOption {
public:
    aeraOption(const std::string& name, const std::string& desc, std::function<void()> action = {})
        : baseOption(name, desc, std::move(action)) {}
    aeraOption(const std::string& name, std::function<void()> action = {})
        : aeraOption(name, {}, std::move(action)) {}

    eOptionTypes type() const override { return eOptionTypes::Regular; }
};

class aeraBreakOption : public baseOption {
public:
    explicit aeraBreakOption(const std::string& name) : baseOption(name, {}, {}) {}

    eOptionTypes type() const override { return eOptionTypes::Break; }
};

class aeraToggleOption : public baseOption {
public:
    aeraToggleOption(const std::string& name, bool& value, std::function<void()> action = {})
        : baseOption(name, {}, std::move(action)), m_value(value) {}
    std::string valueText() const override { return m_value ? "ON" : "OFF"; }
    bool* toggleValuePtr() override { return &m_value; }

    void action(eActionType type) override {
        if (type == eActionType::Enter) m_value = !m_value;
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Toggle; }
private:
    bool& m_value;
};

template <typename T>
class aeraNumberOption : public baseOption {
public:
    std::string valueText() const override {
        return math::remove_zeros(math::to_fixed((double)m_value, 2));
    }
    aeraNumberOption(const std::string& name, const std::string& description,
                     T& value, T min, T max, T step = T(1), bool enableEdit = false,
                     bool onChange = false, std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_value(value), m_min(min),
          m_max(max), m_step(step), m_enableEdit(enableEdit), m_onChange(onChange) {}
    aeraNumberOption(std::string name, T& value, T min, T max, T step = T(1),
                     bool enableEdit = false, bool onChange = false,
                     std::function<void()> action = {})
        : aeraNumberOption(name, {}, value, min, max, step, enableEdit, onChange,
                           std::move(action)) {}

    void action(eActionType type) override {
        bool run = false;
        if (type == eActionType::Left) run = decrement();
        else if (type == eActionType::Right) run = increment();
        else if (type == eActionType::Enter && m_enableEdit && deadops_ui::g_numberEditHook) {
            float v = (float)m_value;
            if (!deadops_ui::g_numberEditHook(v, (float)m_min, (float)m_max))
                v = (float)m_value + (float)m_step;
            if (!math::are_numbers_equal((T)v, m_value)) { m_value = (T)v; run = true; }
        }
        if (run && m_onChange) invoke();
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
private:
    bool decrement() {
        if (math::are_numbers_equal(m_value, m_min)) { m_value = m_max; return false; }
        T next = m_value - m_step;
        if (next < m_min) next = m_min;
        m_value = next; return true;
    }
    bool increment() {
        if (math::are_numbers_equal(m_value, m_max)) { m_value = m_min; return false; }
        T next = m_value + m_step;
        if (next > m_max) next = m_max;
        m_value = next; return true;
    }
    T& m_value; T m_min, m_max, m_step; bool m_enableEdit, m_onChange;
};

template <typename T>
class aeraVectorOption : public baseOption {
public:
    std::string valueText() const override {
        if (m_value.empty()) return "(empty)";
        const std::size_t p = (std::size_t)std::clamp<int64_t>(m_pos, 0, (int64_t)m_value.size() - 1);
        return m_value[p];
    }
    aeraVectorOption(const std::string& name, const std::string& description,
                     std::vector<T> value, int64_t& pos, bool onChange = false,
                     std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_value(std::move(value)),
          m_pos(pos), m_onChange(onChange) {}
    aeraVectorOption(std::string name, std::vector<T> value, int64_t& pos,
                     bool onChange = false, std::function<void()> action = {})
        : aeraVectorOption(name, {}, std::move(value), pos, onChange, std::move(action)) {}

    void action(eActionType type) override {
        bool run = false;
        if (!m_value.empty()) {
            if (type == eActionType::Left) {
                run = true;
                m_pos = m_pos <= 0 ? (int64_t)m_value.size() - 1 : m_pos - 1;
            } else if (type == eActionType::Right) {
                run = true;
                m_pos = (m_pos + 1) % (int64_t)m_value.size();
            }
        }
        if (run && m_onChange) invoke();
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
private:
    std::vector<T> m_value; int64_t& m_pos; bool m_onChange;
};

// DeadOps config row implemented with the Aera drawing API, so config and
// base-style options share one coordinate space (NDC).
class aeraConfigOption : public baseOption {
public:
    std::string valueText() const override {
        char v[96] = {};
        overlay::configOptionValue(m_index, v, sizeof(v));
        return v;
    }
    aeraConfigOption(const std::string& label, int index)
        : baseOption(label, "SELECT / LEFT / RIGHT to change."), m_index(index) {}

    void action(eActionType type) override {
        if (type == eActionType::Left) overlay::configOptionAdjustUnlocked(m_index, -1);
        else if (type == eActionType::Right) overlay::configOptionAdjustUnlocked(m_index, 1);
        else if (type == eActionType::Enter && deadops_ui::g_numberEditHook) {
            overlay::ConfigSlider s{};
            if (overlay::configOptionSliderUnlocked(m_index, &s)) {
                float v = s.value;
                if (!deadops_ui::g_numberEditHook(v, s.min, s.max))
                    v = s.value + (s.max > s.min ? (s.max - s.min) / 100.0f : 1.0f);
                overlay::configOptionSetValueUnlocked(m_index, v);
            } else return;
        } else return;
        deadops_ui::g_rebuildPending = true;
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
    int index() const { return m_index; }
private:
    int m_index;
};

// Palette slot selector. Names are read live from the role table so the row
// is always populated, even after a menu rebuild.
class aeraColorSlotOption : public baseOption {
public:
    aeraColorSlotOption()
        : baseOption("COLOR SLOT", "LEFT / RIGHT to select a colour slot.") {}
    std::string valueText() const override {
        const int n = deadops_ui::kColorCount;
        const int slot = std::clamp<int>((int)deadops_ui::g_colorSlot, 0, n - 1);
        return deadops_ui::kColorLabels[slot];
    }

    void action(eActionType type) override {
        const int n = deadops_ui::kColorCount;
        if (type == eActionType::Left)
            deadops_ui::g_colorSlot = deadops_ui::g_colorSlot <= 0 ? n - 1 : deadops_ui::g_colorSlot - 1;
        else if (type == eActionType::Right)
            deadops_ui::g_colorSlot = (deadops_ui::g_colorSlot + 1) % n;
    }
    eOptionTypes type() const override { return eOptionTypes::Vector; }
};

// Edits one channel of the selected palette slot in place.
class aeraColorChannelOption : public baseOption {
public:
    aeraColorChannelOption(const std::string& name, std::function<int()> role, int channel)
        : baseOption(name, "LEFT / RIGHT to adjust (8-step)."),
          m_role(std::move(role)), m_channel(channel) {}
    std::string valueText() const override {
        char v[24];
        snprintf(v, sizeof(v), "%d", channelValue());
        return v;
    }

    void action(eActionType type) override {
        int next = channelValue();
        if (type == eActionType::Left) next -= 8;
        else if (type == eActionType::Right) next += 8;
        else if (type == eActionType::Enter && deadops_ui::g_numberEditHook) {
            float v = (float)next;
            if (!deadops_ui::g_numberEditHook(v, 0.0f, 255.0f)) v = (float)next + 8.0f;
            next = (int)v;
        } else return;
        next = std::clamp(next, 0, 255);
        const int slot = m_role();
        uint32_t packed = deadops_ui::g_guiStyle.palette[slot];
        const uint32_t mask = 0xFFu << (m_channel * 8);
        packed = (packed & ~mask) | ((uint32_t)next << (m_channel * 8));
        deadops_ui::setPaletteColor((deadops_ui::ColorRole)slot,
                                    deadops_ui::unpackColor(packed));
    }
    eOptionTypes type() const override { return eOptionTypes::Number; }
private:
    int channelValue() const {
        return (deadops_ui::g_guiStyle.palette[m_role()] >> (m_channel * 8)) & 0xFF;
    }
    std::function<int()> m_role; int m_channel;
};

class aeraSubmenuOption : public baseOption {
public:
    aeraSubmenuOption(const std::string& name, const std::string& description,
                      submenu* target, std::function<void()> action = {})
        : baseOption(name, description, std::move(action)), m_target(target) {}
    aeraSubmenuOption(const std::string& description, submenu* target,
                      std::function<void()> action = {})
        : baseOption(target ? target->name() : "", description, std::move(action)), m_target(target) {}
    explicit aeraSubmenuOption(submenu* target, std::function<void()> action = {})
        : aeraSubmenuOption(target ? target->name() : "", {}, target, std::move(action)) {}

    void action(eActionType type) override {
        if (type == eActionType::Enter && m_target) pushMenu(m_target);
        baseOption::action(type);
    }
    eOptionTypes type() const override { return eOptionTypes::Submenu; }
private:
    submenu* m_target;
};

// ------------------------------------------------------------ composition

} // namespace aera
} // namespace deadops_ui
