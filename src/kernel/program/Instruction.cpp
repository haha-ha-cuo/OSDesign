#include "kernel/program/Instruction.h"
#include "kernel/memory/Dram.h"

#include <sstream>
#include <stdexcept>

Instruction Instruction::parseInstruction(const std::string& line) {
    std::istringstream input(line);
    std::string operation;
    input >> operation;

    Instruction instruction{};
    if (operation == "COMPUTE") {
        instruction.type = COMPUTE;
    } else if (operation == "THREAD_CREATE") {
        instruction.type = ThreadCreate;
    } else if (operation == "THREAD_JOIN") {
        instruction.type = ThreadJoin;
    } else if (operation == "THREAD_EXIT") {
        instruction.type = ThreadExit;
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
    } else if (operation == "PUT") {
        instruction.type = PUT;
    } else if (operation == "GET") {
        instruction.type = GET;
    } else if (operation == "JUMP") {
        instruction.type = JUMP;
    } else if (operation == "LOOP") {
        instruction.type = LOOP;
    } else if (operation == "P") {
        instruction.type = P;
    } else if (operation == "V") {
        instruction.type = V;
    } else if (operation == "REQUEST") {
        instruction.type = REQUEST;
    } else if (operation == "RELEASE") {
        instruction.type = RELEASE;
    } else if (operation == "SEND") {
        instruction.type = SEND;
    } else if (operation == "RECV") {
        instruction.type = RECV;
    } else {
        throw std::invalid_argument("未知指令：" + operation);
    }

    if (instruction.type != Yield && instruction.type != RECV && instruction.type != GET &&
        instruction.type != ThreadExit) {
        if (!(input >> instruction.argument)) {
            throw std::invalid_argument("指令需要一个整数参数：" + operation);
        }
        if (instruction.type == JUMP || instruction.type == LOOP ||
            instruction.type == ThreadCreate) {
            if (instruction.argument < 0) {
                throw std::invalid_argument("跳转目标不能为负数：" + operation);
            }
        } else if (instruction.type == ACCESS || instruction.type == WRITE) {
            if (!Dram::validSharedIndex(instruction.argument)) {
                throw std::invalid_argument("共享缓冲区下标越界：" + operation);
            }
        } else if (instruction.type == P || instruction.type == V) {
            if (instruction.argument < 0 || instruction.argument > 2) {
                throw std::invalid_argument("PV操作参数不正确" + operation);
            }
        } else if (instruction.type != Exit && instruction.type != PUT &&
                   instruction.argument <= 0) {
            throw std::invalid_argument("参数必须大于零：" + operation);
        }
    }

    if ((instruction.type == WRITE || instruction.type == SEND) && !(input >> instruction.value)) {
        throw std::invalid_argument(operation + " 需要一个整数值");
    }
    if (instruction.type == LOOP && (!(input >> instruction.value) || instruction.value <= 0)) {
        throw std::invalid_argument("LOOP 的总轮数必须为正整数");
    }

    std::string extra;
    if (input >> extra) {
        throw std::invalid_argument("指令包含多余参数：" + operation);
    }

    return instruction;
}
