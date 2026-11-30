#include "../include/Instruction.h"

#include <sstream>
#include <stdexcept>

Instruction Instruction::parseInstruction(const std::string& line) {
    std::istringstream input(line);
    std::string operation;
    input >> operation;

    Instruction instruction{};
    if (operation == "COMPUTE") {
        instruction.type = COMPUTE;
    } else if (operation == "IO") {
        instruction.type = IO;
    } else if (operation == "READ") {
        instruction.type = READ;
    } else if (operation == "YIELD") {
        instruction.type = Yield;
    } else if (operation == "EXIT") {
        instruction.type = Exit;
    } else if (operation == "ACCESS") {
        instruction.type = ACCESS;
    } else if (operation == "WRITE") {
        instruction.type = WRITE;
    } else {
        throw std::invalid_argument("未知指令：" + operation);
    }

    if (instruction.type != Yield) {
        if (!(input >> instruction.argument)) {
            throw std::invalid_argument("指令需要一个整数参数：" + operation);
        }
        if (instruction.type == ACCESS || instruction.type == WRITE) {
            if (instruction.argument < 0) {
                throw std::invalid_argument("缓冲区下标不能为负数：" + operation);
            }
        } else if (instruction.type != Exit && instruction.argument <= 0) {
            throw std::invalid_argument("执行时间必须大于零：" + operation);
        }
    }

    if (instruction.type == WRITE && !(input >> instruction.value)) {
        throw std::invalid_argument("WRITE 需要一个整数写入值");
    }

    std::string extra;
    if (input >> extra) {
        throw std::invalid_argument("指令包含多余参数：" + operation);
    }

    return instruction;
}
