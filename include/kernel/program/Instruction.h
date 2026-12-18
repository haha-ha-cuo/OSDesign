#ifndef OSDESIGN_INSTRUCTION_H
#define OSDESIGN_INSTRUCTION_H

#include <string>

class Instruction {
public:
    enum InstructionType {
        COMPUTE,
        IO,
        READ,
        Yield,
        Exit,
        ACCESS,
        WRITE,
        PUT,
        GET,
        JUMP,
        LOOP,
        P,
        V,
        REQUEST,
        RELEASE,
        SEND,
        RECV,
        ThreadCreate,
        ThreadJoin,
        ThreadExit
    };

    InstructionType type;
    int argument = 0;
    int value = 0; // WRITE 的写入值、SEND 的消息值或 LOOP 的总轮数（含首次执行）

    static Instruction parseInstruction(const std::string& line);
};

#endif
