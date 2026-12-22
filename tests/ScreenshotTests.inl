TEST_CASE("BGRA screenshot fidelity and failure propagation", "[.capture-probe]")
{
    namespace Shots = Arc::Rendering::Screenshot;
    const auto* path = std::getenv("ARC_SCREENSHOT_DIR");
    REQUIRE(path);
    const auto dir = Arc::Core::pathFromUtf8(path);
    const std::string mode = std::getenv("ARC_PROBE_CASE") ? std::getenv("ARC_PROBE_CASE") : "ok";
    const unsigned char bgra[] = {3,2,1,0,6,5,4,1,99,99,99,99,9,8,7,128,12,11,10,255,99,99,99,99};
    const auto save = [&](std::string name, bool flip) {
        return Shots::save(dir,name,2,2,12,bgra,sizeof(bgra),flip,0,flip ? 2 : 1);
    };
    const bool opened = Shots::begin(dir,2,2);
    if (mode == "reserve" || mode == "existing" || mode == "quota") {
        REQUIRE_FALSE(opened);
        REQUIRE(Shots::finish(0) != 0);
        return;
    }
    REQUIRE(opened);
    if (mode == "blocked") {
        REQUIRE_FALSE(save("normal",false));
    } else {
        REQUIRE(save("normal",false));
        if(mode == "ok") {
            REQUIRE(save("flip",true));
            REQUIRE(save("repeat",false));
            REQUIRE(Shots::alias(dir,"reference","normal.bmp"));
            REQUIRE(Shots::file(dir,"normal") == Shots::file(dir,"reference"));
            REQUIRE(Shots::file(dir,"repeat") == Shots::file(dir,"normal"));
            REQUIRE(Shots::finish(0) == 0);
            return;
        }
        if(mode == "pending") REQUIRE_FALSE(Shots::queueRequest(0,2,"-pending").empty());
        else REQUIRE_FALSE(save("next",true));
    }
    REQUIRE(Shots::finish(17) == 17);
    REQUIRE(Shots::failed());
}
