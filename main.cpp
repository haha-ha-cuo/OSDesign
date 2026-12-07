#include "scenarios/Demo.h"

#include <string_view>

int main(int argc, char* argv[]) {
    const bool producerConsumer = argc == 2 && std::string_view(argv[1]) == "--producer-consumer";
    return scenarios::runDemo(producerConsumer);
}
