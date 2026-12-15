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
        JUMP,
        P,
        V,
        REQUEST,
        RELEASE,
        SEND,
        RECV
    };

    InstructionType type;
    int argument = 0;
    int value = 0;

    static Instruction parseInstruction(const std::string& line);
};

#endif
