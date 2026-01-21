#include <iostream>
#include <string>

int main(int argc, char** argv) {
    int n = 0;
    int base_port = 0;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--n" && i + 1 < argc) n = std::stoi(argv[++i]);
        else if (arg == "--base_port" && i + 1 < argc) base_port = std::stoi(argv[++i]);
    }

    std::cout << "controller up | n=" << n << " | base_port=" << base_port << std::endl;
    return 0;
}
