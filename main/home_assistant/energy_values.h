#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include "ha_client.h"

namespace ha {
// Snapshot for a single render. Bind by field, never by row position or HA entity ID.
struct EnergyValues {
    std::string grid, grid_power, grid_voltage, output_voltage, mode, load, charge;
    std::string battery_details, battery_power, runtime, today, reserve;
    int segments = -1;
    int direction = 0;  // +1 into the battery, -1 out of it.
    bool connected = false, offline = false, online = false;
    bool reverse = false, grid_flow = false, house_flow = false;

    struct Reading {
        double number = NAN;
        std::string_view unit;
        std::string_view text;
        explicit Reading(std::string_view state) : text(state) {
            if (state.empty())
                return;
            auto split = state.find(' ');
            auto value = std::string(state.substr(0, split));
            char* end = nullptr;
            double n = std::strtod(value.c_str(), &end);
            if (end != value.c_str() && !*end && std::isfinite(n) && std::abs(n) < 1e9)
                number = n;
            if (split != state.npos)
                unit = state.substr(split + 1);
        }
        double watts() const {
            if (unit == "kW" || unit == "кВт")
                return number * 1000;
            return unit == "W" || unit == "Вт" || unit.empty() ? number : NAN;
        }
    };
    static std::string Format(double n, int decimals, const char* unit) {
        if (!std::isfinite(n))
            return "--";
        char buffer[40];
        snprintf(buffer, sizeof(buffer), "%.*f", decimals, n);
        std::string value = buffer;
        auto dot = value.find('.');
        if (dot != value.npos) {
            while (value.back() == '0')
                value.pop_back();
            if (value.back() == '.')
                value.pop_back();
            else
                value[dot] = ',';
        }
        if (value == "-0")
            value = "0";
        if (dot == value.npos)
            dot = value.size();
        if (dot > 3 + (value.front() == '-' ? 1u : 0u))
            value.insert(dot - 3, " ");
        return value + unit;
    }
    static std::string Duration(double hours) {
        if (!std::isfinite(hours) || hours < 0 || hours > 9999)
            return "--";
        int minutes = std::lround(hours * 60);
        return std::to_string(minutes / 60) + " ч " + std::to_string(minutes % 60) + " мин";
    }
    explicit EnergyValues(const std::vector<Entity>& entities) {
        auto get = [&](std::string_view key) {
            for (const auto& item : entities)
                if (item.meter && key == item.meter)
                    return Reading(item.state);
            return Reading("");
        };
        auto network = get("grid");
        connected = network.text == "Есть";
        offline = network.text == "Нет";
        grid = connected ? "Сеть доступна" : offline ? "Нет сети" : "Сеть: нет данных";
        auto mains = get("import").watts(), demand = get("load").watts();
        reverse = mains < 0;
        grid_power = Format(std::abs(mains), 0, " Вт");
        load = Format(demand, 0, " Вт");
        auto volts = [](Reading r) {
            return r.unit == "V" || r.unit == "В" || r.unit.empty() ? r.number : NAN;
        };
        grid_voltage = Format(volts(get("voltage")), 1, " В");
        output_voltage = Format(volts(get("outputVoltage")), 1, " В");
        auto status = get("inverter");
        online = status.text == "Есть" || (status.text.empty() && output_voltage != "--");
        grid_flow = connected && online && std::isfinite(mains) && std::abs(mains) >= 0.5;
        house_flow = online && demand >= 0.5;
        double power = get("battery").watts();
        // WattSeek reports negative power when charging.
        direction = power < 0 ? 1 : power > 0 ? -1 : 0;
        mode = !online                 ? (status.text.empty() ? "--" : "Нет связи")
               : direction > 0         ? "Зарядка"
               : direction < 0         ? "Разряд"
               : offline               ? "От АКБ"
               : connected             ? "От сети"
               : status.text == "Есть" ? "В сети"
                                       : "--";
        battery_power = Format(std::abs(power), 0, " Вт");
        const auto level = get("soc");
        double pct = level.number;
        if (pct >= 0 && pct <= 100 && (level.unit == "%" || level.unit.empty()))
            segments = std::lround(pct * 32 / 100);
        charge = segments < 0 ? "--" : Format(pct, 0, "%");
        double voltage = volts(get("batteryVoltage"));
        auto temp = get("temperature");
        if (!temp.unit.empty() && temp.unit != "°C" && temp.unit != "°F" && temp.unit != "°С")
            temp.number = NAN;
        battery_details = Format(voltage, 1, " В") + "   ·   " +
                          Format(temp.number, 1, temp.unit == "°F" ? " °F" : " °C");
        auto energy = [](Reading r) {
            if (r.unit == "Wh" || r.unit == "Вт·ч")
                return r.number / 1000;
            return r.unit == "kWh" || r.unit == "кВт·ч" || r.unit.empty() ? r.number : NAN;
        };
        today = Format(energy(get("today")), 2, " кВт·ч");
        auto remaining = get("reserve");
        double kwh = remaining.unit == "Ah" || remaining.unit == "А·ч"
                         ? remaining.number * voltage / 1000
                         : energy(remaining);
        if (kwh < 0)
            kwh = NAN;
        reserve = Format(kwh, 2, " кВт·ч");
        auto eta = get("runtime");
        if (eta.unit == "%") {
            // Constant AC load, retaining 10% of nominal capacity. No conversion loss model.
            const double soc = eta.number;
            runtime = "--";
            if (soc >= 0 && soc <= 100 && demand > 0 && std::isfinite(kwh)) {
                auto hours = soc <= 10 ? 0 : kwh * 1000 * (soc - 10) / soc / demand;
                runtime = Duration(hours);
                if (runtime != "--")
                    runtime = "~ " + runtime;
            }
        } else if (eta.unit == "min" || eta.unit == "мин")
            runtime = Duration(eta.number / 60);
        else if (eta.unit == "s" || eta.unit == "с")
            runtime = Duration(eta.number / 3600);
        else if (eta.unit == "h" || eta.unit == "ч")
            runtime = Duration(eta.number);
        else
            runtime = eta.text.empty() || eta.text == "Нет данных" ? "--" : std::string(eta.text);
    }
};
}  // namespace ha
