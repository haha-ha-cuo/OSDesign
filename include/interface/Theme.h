#ifndef OSDESIGN_INTERFACE_THEME_H
#define OSDESIGN_INTERFACE_THEME_H

#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>

#include <array>
#include <deque>
#include <string>
#include <string_view>

namespace interface::theme {

struct HitRegion {
    int action;
    ftxui::Box box{0, -1, 0, -1};
};

// 每次渲染前清空，再按实际布局登记；对象须比本帧元素存活更久。
class HitRegions {
public:
    void Clear();
    ftxui::Element Bind(int action, ftxui::Element element);
    const HitRegion* Find(int x, int y) const;

private:
    std::deque<HitRegion> regions_;
};

extern const ftxui::Color kBackground;
extern const ftxui::Color kPanel;
extern const ftxui::Color kBorder;
extern const ftxui::Color kText;
extern const ftxui::Color kMuted;
extern const ftxui::Color kAccent;
extern const ftxui::Color kRed;
extern const ftxui::Color kSelection;
extern const ftxui::Color kHeader;
extern const ftxui::Color kStripe;
extern const ftxui::Color kControl;
extern const ftxui::Color kGrid;

int TextWidth(std::string_view text);

// 按终端显示宽度截断并补空格，供表格列对齐使用。
std::string FitText(std::string_view text, int width);

// 表格单元：左侧留一格内边距，再按宽度对齐。
ftxui::Element Cell(std::string_view text, int width);

// 统一的面板：标题行、分隔线、内容与细边框。
ftxui::Element Panel(std::string_view title, ftxui::Element body);

// 顶部标签栏高 4 行；渲染时写入点击区域，boxes 须比返回的元素存活更久。
ftxui::Element TabBar(int activeTab, std::array<ftxui::Box, 3>& boxes);

// 图标按钮的视觉效果，聚焦时使用更亮的背景。
ftxui::Element IconButton(std::string_view glyph, const ftxui::Color& glyphColor, bool focused);

// 磁盘摘要使用的固定段数占用条。
ftxui::Element SegmentedBar(double ratio, int segments);

// 内存面板使用可伸缩的分段条，避免固定段数把左右两个摘要面板挤成不等宽。
ftxui::Element FlexibleBar(double ratio);

// 用三行字符放大百分比，适用于摘要区域。
ftxui::Element LargePercent(std::string_view value);

// 用整块字符铺满可用区域，作为对话框的不透明背景。
ftxui::Element SolidBackground(const ftxui::Color& color);

ftxui::Element DimText(std::string text);
ftxui::Element KeyHint(std::string_view key, std::string_view description);
ftxui::Element LabelValue(std::string_view label, std::string_view value, int labelWidth);

} // namespace interface::theme

#endif // OSDESIGN_INTERFACE_THEME_H
