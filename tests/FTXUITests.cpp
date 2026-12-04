#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/screen.hpp>

#include <iostream>
#include <stdexcept>
#include <string>

int main() {
    try {
        int clicks = 0;
        bool checked = false;
        auto button = ftxui::Button("Run", [&] { ++clicks; });
        auto checkbox = ftxui::Checkbox("Show processes", &checked);

        // 直接发送事件，让自动测试无需等待终端输入。
        if (!button->OnEvent(ftxui::Event::Return) || clicks != 1) {
            throw std::runtime_error("按钮回车事件未触发回调");
        }
        if (!checkbox->OnEvent(ftxui::Event::Character(' ')) || !checked) {
            throw std::runtime_error("复选框空格事件未选中");
        }
        if (!checkbox->OnEvent(ftxui::Event::Character(' ')) || checked) {
            throw std::runtime_error("复选框再次按空格未取消选中");
        }

        auto document = ftxui::vbox({
                            ftxui::text("OSDesign / FTXUI") | ftxui::bold,
                            ftxui::separator(),
                            ftxui::hbox({ftxui::text("CPU: "), ftxui::text("Ready")}),
                            button->Render(),
                            checkbox->Render(),
                        }) |
                        ftxui::border;

        // 固定画布大小，避免测试结果依赖运行环境的终端尺寸。
        auto screen =
            ftxui::Screen::Create(ftxui::Dimension::Fixed(40), ftxui::Dimension::Fixed(9));
        ftxui::Render(screen, document);
        const auto output = screen.ToString();
        for (const std::string label :
             {"OSDesign / FTXUI", "CPU: Ready", "Run", "Show processes"}) {
            if (output.find(label) == std::string::npos) {
                throw std::runtime_error("渲染结果缺少文本：" + label);
            }
        }

        std::cout << output << "\nFTXUI 渲染与事件测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
