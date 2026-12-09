#include "interface/Theme.h"

#include <ftxui/screen/color.hpp>
#include <ftxui/screen/string.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace interface::theme {

using ftxui::Element;
using ftxui::Elements;
using ftxui::filler;
using ftxui::hbox;
using ftxui::text;
using ftxui::vbox;

// 设计稿配色：统一黑白灰，浅蓝只用于 CPU 折线、选中指示、标签指示线与新增图标。
const ftxui::Color kBackground = ftxui::Color::RGB(0x10, 0x10, 0x10);
const ftxui::Color kPanel = ftxui::Color::RGB(0x15, 0x15, 0x15);
const ftxui::Color kBorder = ftxui::Color::RGB(0x35, 0x35, 0x35);
const ftxui::Color kText = ftxui::Color::RGB(0xE8, 0xE8, 0xE8);
const ftxui::Color kMuted = ftxui::Color::RGB(0x96, 0x96, 0x96);
const ftxui::Color kAccent = ftxui::Color::RGB(0x96, 0xB9, 0xFF);
const ftxui::Color kRed = ftxui::Color::RGB(0xD9, 0x89, 0x89);
const ftxui::Color kSelection = ftxui::Color::RGB(0x30, 0x30, 0x30);
const ftxui::Color kHeader = ftxui::Color::RGB(0x24, 0x24, 0x24);
const ftxui::Color kStripe = ftxui::Color::RGB(0x1B, 0x1B, 0x1B);
const ftxui::Color kControl = ftxui::Color::RGB(0x29, 0x29, 0x29);
const ftxui::Color kGrid = ftxui::Color::RGB(0x2D, 0x2D, 0x2D);

void HitRegions::Clear() {
    regions_.clear();
}

Element HitRegions::Bind(int action, Element element) {
    regions_.push_back({action});
    return std::move(element) | ftxui::reflect(regions_.back().box);
}

const HitRegion* HitRegions::Find(int x, int y) const {
    for (const auto& region : regions_)
        if (region.box.Contain(x, y)) return &region;
    return nullptr;
}

int TextWidth(std::string_view text) {
    return ftxui::string_width(text);
}

std::string FitText(std::string_view text, int width) {
    if (width <= 0) return {};
    std::string result;
    int used = 0;
    for (const std::string& glyph : ftxui::Utf8ToGlyphs(text)) {
        const int glyphWidth = ftxui::string_width(glyph);
        if (used + glyphWidth > width) break;
        result += glyph;
        used += glyphWidth;
    }
    if (used < width) result.append(static_cast<std::size_t>(width - used), ' ');
    return result;
}

Element Cell(std::string_view value, int width) {
    if (width <= 1) return text(FitText(value, std::max(width, 0)));
    return text(" " + FitText(value, width - 1));
}

Element Panel(std::string_view title, Element body) {
    Element header = hbox({
        text(" "),
        text(title) | ftxui::bold,
        filler(),
    });
    return vbox({
               std::move(header),
               ftxui::separator() | ftxui::color(kBorder),
               std::move(body) | ftxui::flex,
           }) |
           ftxui::color(kText) | ftxui::borderStyled(ftxui::BorderStyle::LIGHT, kBorder) |
           ftxui::bgcolor(kPanel);
}

Element TabBar(int activeTab, std::array<ftxui::Box, 3>& boxes) {
    const char* labels[] = {"1 活动监视器", "2 文件资源管理器", "3 终端"};
    Elements tabs;
    tabs.push_back(text("  "));
    for (int index = 0; index < 3; ++index) {
        const bool active = index == activeTab;
        const int width = TextWidth(labels[index]) + 4;
        Element label = hbox({
            text(" "),
            text(labels[index]) | ftxui::color(active ? kText : kMuted) |
                (active ? ftxui::bold : ftxui::dim),
            filler(),
        });
        label = label | ftxui::bgcolor(active ? kHeader : kBackground);
        std::string line;
        for (int column = 0; column < width; ++column)
            line += "─";
        Element indicator = text(line) | ftxui::color(active ? kAccent : kBorder);
        tabs.push_back(vbox({std::move(label), std::move(indicator)}) |
                       ftxui::size(ftxui::WIDTH, ftxui::EQUAL, width) |
                       ftxui::reflect(boxes[static_cast<std::size_t>(index)]));
        tabs.push_back(text("  "));
    }
    tabs.push_back(filler());
    return vbox({
        text(" "),
        hbox(std::move(tabs)),
        hbox({text("  "), ftxui::separator() | ftxui::color(kBorder) | ftxui::flex, text("  ")}),
    });
}

Element IconButton(std::string_view glyph, const ftxui::Color& glyphColor, bool focused) {
    Element button = text(" " + std::string(glyph) + " ") | ftxui::color(glyphColor) |
                     ftxui::bgcolor(focused ? kSelection : kControl);
    if (focused) button = button | ftxui::bold;
    return button;
}

Element SegmentedBar(double ratio, int segments) {
    ratio = std::clamp(ratio, 0.0, 1.0);
    const int filled = static_cast<int>(ratio * segments + 0.5);
    Elements cells;
    for (int index = 0; index < segments; ++index) {
        cells.push_back(text(index < filled ? "█" : "░") |
                        ftxui::color(index < filled ? kText : kBorder));
    }
    return hbox(std::move(cells));
}

Element FlexibleBar(double ratio) {
    ratio = std::clamp(ratio, 0.0, 1.0);
    return ftxui::canvas([ratio](ftxui::Canvas& canvas) {
               const int cellCount = canvas.width() / 2;
               if (cellCount <= 0) return;
               const int filledCells = static_cast<int>(ratio * cellCount);
               for (int index = 0; index < cellCount; ++index) {
                   ftxui::Cell cell;
                   const bool filled = index < filledCells;
                   cell.character = index % 2 == 0 ? (filled ? "█" : "░") : " ";
                   cell.foreground_color = filled ? kText : kBorder;
                   cell.background_color = kPanel;
                   canvas.DrawCell(index * 2, 0, cell);
               }
           }) |
           ftxui::flex | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, 1);
}

Element LargePercent(std::string_view value) {
    const char* digits[][3] = {
        {"█▀█", "█ █", "█▄█"}, {" ▀█", "  █", "  █"}, {"▀▀█", "█▀▀", "█▄▄"}, {"▀▀█", " ▀█", "▄▄█"},
        {"█ █", "▀▀█", "  █"}, {"█▀▀", "▀▀█", "▄▄█"}, {"█▀▀", "█▀█", "█▄█"}, {"▀▀█", "  █", "  █"},
        {"█▀█", "█▀█", "█▄█"}, {"█▀█", "▀▀█", "▄▄█"},
    };
    const char* percent[] = {"▪ ╱", " ╱ ", "╱ ▪"};
    Elements rows;
    for (int row = 0; row < 3; ++row) {
        std::string line;
        for (char ch : value) {
            if (!line.empty()) line += ' ';
            if (ch >= '0' && ch <= '9') line += digits[ch - '0'][row];
            else if (ch == '.')
                line += row == 2 ? "▪" : " ";
            else if (ch == '%')
                line += percent[row];
        }
        rows.push_back(text(line) | ftxui::color(kText));
    }
    return vbox(std::move(rows));
}

Element SolidBackground(const ftxui::Color& color) {
    return ftxui::canvas([color](ftxui::Canvas& canvas) {
               ftxui::Cell cell;
               cell.character = " ";
               cell.background_color = color;
               for (int y = 0; y < canvas.height(); y += 4) {
                   for (int x = 0; x < canvas.width(); x += 2) {
                       canvas.DrawCell(x, y, cell);
                   }
               }
           }) |
           ftxui::flex;
}

Element DimText(std::string value) {
    return text(std::move(value)) | ftxui::color(kMuted);
}

Element KeyHint(std::string_view key, std::string_view description) {
    return hbox({
        text(std::string(key)) | ftxui::color(kText) | ftxui::bold,
        text("  "),
        text(std::string(description)) | ftxui::color(kText),
    });
}

Element LabelValue(std::string_view label, std::string_view value, int labelWidth) {
    return hbox({
        text(" " + FitText(label, labelWidth - 1)) | ftxui::color(kMuted),
        text(std::string(value)) | ftxui::color(kText),
    });
}

} // namespace interface::theme
