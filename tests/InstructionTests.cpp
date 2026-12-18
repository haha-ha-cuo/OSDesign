#include "kernel/core/Core.h"
#include "kernel/process/Process.h"
#include "kernel/program/Instruction.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

int main() {
    const auto directory =
        std::filesystem::temp_directory_path() /
        ("osdesign-instructions-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(directory)) {
        std::cerr << "无法创建测试目录\n";
        return 1;
    }

    try {
        const std::vector<std::pair<std::string, Instruction>> valid{
            {"COMPUTE 5", {Instruction::COMPUTE, 5}},
            {"\tIO 3\r", {Instruction::IO, 3}},
            {"READ 2", {Instruction::READ, 2}},
            {"THREAD_CREATE 0", {Instruction::ThreadCreate, 0}},
            {"THREAD_JOIN 2", {Instruction::ThreadJoin, 2}},
            {"THREAD_EXIT", {Instruction::ThreadExit}},
            {"YIELD", {Instruction::Yield, 0}},
            {"EXIT 0", {Instruction::Exit, 0}},
            {"EXIT -1", {Instruction::Exit, -1}},
            {"ACCESS 0", {Instruction::ACCESS, 0}},
            {"ACCESS 9999", {Instruction::ACCESS, 9999}},
            {"WRITE 0 42", {Instruction::WRITE, 0, 42}},
            {"WRITE 9999 -7", {Instruction::WRITE, 9999, -7}},
            {"WRITE 10 0", {Instruction::WRITE, 10, 0}},
            {"JUMP 0", {Instruction::JUMP, 0}},
            {"\tJUMP 2 \r", {Instruction::JUMP, 2}},
            {"LOOP 0 10", {Instruction::LOOP, 0, 10}},
            {"\tLOOP 2 1\r", {Instruction::LOOP, 2, 1}},
            {"PUT 0", {Instruction::PUT, 0}},
            {"PUT -11", {Instruction::PUT, -11}},
            {"GET", {Instruction::GET}},
            {"P 0", {Instruction::P, 0}},
            {"P 1", {Instruction::P, 1}},
            {"P 2", {Instruction::P, 2}},
            {"V 0", {Instruction::V, 0}},
            {"V 1", {Instruction::V, 1}},
            {"V 2", {Instruction::V, 2}},
            {"REQUEST 2", {Instruction::REQUEST, 2}},
            {"RELEASE 1", {Instruction::RELEASE, 1}},
            {"SEND 2 -42", {Instruction::SEND, 2, -42}},
            {"RECV", {Instruction::RECV}},
        };
        for (const auto& [line, expected] : valid) {
            const auto actual = Instruction::parseInstruction(line);
            if (actual.type != expected.type || actual.argument != expected.argument ||
                actual.value != expected.value) {
                throw std::runtime_error("解析结果错误：" + line);
            }
        }

        for (const std::string line : {"",
                                       "THREAD_CREATE -1",
                                       "THREAD_JOIN 0",
                                       "THREAD_EXIT 1",
                                       "UNKNOWN 1",
                                       "COMPUTE",
                                       "IO 0",
                                       "READ -1",
                                       "COMPUTE 1.5",
                                       "COMPUTE 999999999999999999999",
                                       "EXIT text",
                                       "EXIT",
                                       "YIELD 1",
                                       "REQUEST 0",
                                       "REQUEST 1 2",
                                       "RELEASE -1",
                                       "SEND 0 42",
                                       "SEND 2",
                                       "RECV 1",
                                       "COMPUTE 2 extra",
                                       "ACCESS",
                                       "ACCESS -1",
                                       "ACCESS 10000",
                                       "ACCESS text",
                                       "ACCESS 1.5",
                                       "ACCESS 0 extra",
                                       "WRITE",
                                       "WRITE 0",
                                       "WRITE -1 42",
                                       "WRITE 10000 42",
                                       "WRITE 0 text",
                                       "WRITE 0 1.5",
                                       "WRITE 0 999999999999999999999",
                                       "WRITE 0 42 extra",
                                       "JUMP",
                                       "JUMP -1",
                                       "JUMP text",
                                       "JUMP 1.5",
                                       "JUMP 999999999999999999999",
                                       "JUMP 1 2",
                                       "JUMP 1 extra",
                                       "LOOP",
                                       "LOOP 0",
                                       "LOOP -1 2",
                                       "LOOP 0 0",
                                       "LOOP 0 -1",
                                       "LOOP 0 1.5",
                                       "LOOP 0 text",
                                       "LOOP 0 2 extra",
                                       "PUT",
                                       "PUT 0 11",
                                       "PUT text",
                                       "GET 0",
                                       "P",
                                       "V",
                                       "P -1",
                                       "V -1",
                                       "P 3",
                                       "V 3",
                                       "P text",
                                       "V 1.5",
                                       "P 0 extra",
                                       "V 0 1"}) {
            bool rejected = false;
            try {
                Instruction::parseInstruction(line);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            if (!rejected) {
                throw std::runtime_error("未拒绝非法指令：" + line);
            }
        }

        Core core;
        Process process;
        const auto path = directory / "program.txt";
        {
            std::ofstream file(path, std::ios::binary);
            file << " \t\r\nCOMPUTE 5\r\nIO 3\r\n\nREAD 2\r\nWRITE 0 42\r\nACCESS "
                    "0\r\nYIELD\r\nEXIT 0";
        }
        if (core.loadfile(&process, path.string()) != Core::SUCCESS) {
            throw std::runtime_error("无法加载包含空白行、CRLF 和无末尾换行的程序");
        }
        if (process.programs.size() != 7 || process.programs[3].type != Instruction::WRITE ||
            process.programs[3].argument != 0 || process.programs[3].value != 42 ||
            process.programs[4].type != Instruction::ACCESS || process.programs[4].argument != 0) {
            throw std::runtime_error("共享缓冲区读写指令未正确载入进程");
        }
        if (core.loadfile(nullptr, path.string()) != Core::FAILURE ||
            core.loadfile(&process, (directory / "missing.txt").string()) != Core::FAILURE) {
            throw std::runtime_error("未拒绝空指针或不存在的文件");
        }

        for (const std::string content : {"", " \t\n\r\n", "COMPUTE 2\nBAD 3\n"}) {
            {
                std::ofstream file(path);
                file << content;
            }
            if (core.loadfile(&process, path.string()) != Core::FAILURE) {
                throw std::runtime_error("未拒绝空程序或格式错误的程序");
            }
        }

        {
            std::ofstream file(path);
            file << "COMPUTE 1\nEXIT 0\n";
        }
        if (core.loadfile(&process, path.string()) != Core::SUCCESS) {
            throw std::runtime_error("失败后无法重新加载合法程序");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::filesystem::remove_all(directory);
        return 1;
    }

    std::filesystem::remove_all(directory);
    return 0;
}
