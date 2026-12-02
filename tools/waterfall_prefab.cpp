#include "engine/waterfall.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <string_view>

namespace {
float number(std::string_view text) {
    float value{};
    const auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),value);
    if(error!=std::errc{} || end!=text.data()+text.size())
        throw std::invalid_argument("Expected a numeric waterfall setting");
    return value;
}
}

int main(int argc,char** argv) {
    if(argc==1 || std::string_view(argv[1])=="--help") {
        std::cout << "waterfall_prefab OUTPUT.weprefab [--width metres] [--drop-height metres] "
                     "[--flow-speed metres/sec] [--spray-intensity factor]\n";
        return argc==1 ? 1 : 0;
    }
    try {
        engine::WaterfallSettings settings;
        for(int i=2;i<argc;i+=2) {
            const std::string_view option=argv[i];
            if(i+1==argc) throw std::invalid_argument("Missing value for "+std::string(option));
            const auto value=number(argv[i+1]);
            if(option=="--width") settings.width=value;
            else if(option=="--drop-height") settings.dropHeight=value;
            else if(option=="--flow-speed") settings.flowSpeed=value;
            else if(option=="--spray-intensity") settings.sprayIntensity=value;
            else throw std::invalid_argument("Unknown option "+std::string(option));
        }
        auto prefab=engine::makeWaterfallPrefab(settings);
        engine::PrefabAssetArchive::saveFile(argv[1],std::move(prefab));
        return 0;
    } catch(const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
