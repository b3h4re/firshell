#include "app/app.hpp"
#include "provider.hpp"


#include <iostream>

int main(int argc, char** argv) {

    // bthistle::ThistleApp app(argc, argv);
    bthistle::SearchProvider p{};

    auto resp = p.fetch("arch");


    for (auto r : resp) {
        std::cout << r << "\n";
    }


    // app.run();
    

    // return app->run(window);
}
