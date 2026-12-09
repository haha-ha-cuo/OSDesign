#include "interface/App.h"
#include "scenarios/Demo.h"

#include <string_view>

int main(int argc, char* argv[]) {
    if (argc == 2) {
        const std::string_view argument = argv[1];
        if (argument == "--rr" || argument == "--demo") return scenarios::runDemo(false);
        if (argument == "--producer-consumer") return scenarios::runDemo(true);
    }
    return interface::RunApplication();
}
