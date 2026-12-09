#ifndef OSDESIGN_INTERFACE_MODULECOMMANDS_H
#define OSDESIGN_INTERFACE_MODULECOMMANDS_H
#include "interface/Model.h"
#include <string_view>
namespace interface {
// 返回 false 表示不是模块命令；参数或内核错误直接写入终端。
bool ExecuteModuleCommand(AppState& state, std::string_view command);
void PrintModuleHelp(AppState& state, std::string_view module = {});
} // namespace interface
#endif
