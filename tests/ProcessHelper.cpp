#include <csignal>
#include <chrono>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>

int main(int argc, char* argv[])
{
    const std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "streams") {
        if (std::cin.get() != std::char_traits<char>::eof()) {
            return 3;
        }
        std::cout << "output\n";
        std::cerr << "diagnostic\n";
        return 0;
    }
    if (mode == "large") {
        // Fill stderr first, then stdout: draining only stdout first would deadlock.
        std::cerr << std::string(1024 * 1024, 'e');
        std::cout << std::string(1024 * 1024, 'o');
        return 0;
    }
    if (mode == "args") {
        for (int i = 2; i < argc; ++i) {
            const std::string_view value = argv[i];
            std::cout << value.size() << ':' << value << '\n';
        }
        return 0;
    }
    if (mode == "signal") {
        std::cerr << "before signal\n";
        std::raise(SIGKILL);
        return 3;
    }
    if (mode == "slow-output" || mode == "slow-after-eof") {
        std::cerr << "before wait\n";
        if (mode == "slow-after-eof") {
            close(STDOUT_FILENO);
            close(STDERR_FILENO);
        }
        std::this_thread::sleep_for(std::chrono::seconds{3});
        return 0;
    }
    return 127;
}