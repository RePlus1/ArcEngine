#include "../../src/ArcPlayer/PlayerMeasurements.h"

#if defined(_WIN32)
namespace PlayerMeasurementTests {
struct Environment final {
    std::string name;std::optional<std::string> old;
    Environment(const char* key,const std::string& value):name(key) {
        if(const auto* prior=std::getenv(key))old=prior;
        if(_putenv_s(key,value.c_str()))throw std::runtime_error("Cannot set measurement test environment");
    }
    ~Environment(){_putenv_s(name.c_str(),old?old->c_str():"");}
};
}
#endif

TEST_CASE("Player measurements preserve warmup and legacy fields with optional startup phases", "[player][measurements]")
{
#if defined(_WIN32)
    using namespace Arc;
    const auto root=std::filesystem::temp_directory_path();
    REQUIRE(root.is_absolute());
    for(bool profile:{false,true}) {
        const auto path=root/("player-measurements-"+Core::Uuid::generate().toString()+".json");
        PlayerMeasurementTests::Environment output("ARC_PLAYER_PERFORMANCE_FILE",path.string());
        PlayerMeasurementTests::Environment mode("ARC_PLAYER_PROFILE_PHASES",profile?"1":"0");
        Player::PlayerMeasurements measurements;
        measurements.phase("platform");measurements.beginLoad();measurements.phase("resources");measurements.ready();
        for(int i=0;i<240;++i)measurements.frame(.001);
        measurements.finish();
        std::ifstream in(path);nlohmann::json result;in>>result;
        CHECK(result.at("frames")==235);CHECK(result.at("frame_p95_ms")==1.0);
        CHECK(result.at("frame_ms").size()==235);
        CHECK(result.at("startup_ms").get<double>()>=result.at("load_ms").get<double>());
        CHECK(result.contains("startup_phases_ms")==profile);
        if(profile) {
            const auto& phases=result.at("startup_phases_ms");REQUIRE(phases.size()==3);
            CHECK(phases[0].at("name")=="platform");CHECK(phases[1].at("name")=="resources");CHECK(phases[2].at("name")=="script_runtime");
            double sum=0;for(const auto& phase:phases){CHECK(phase.at("ms").get<double>()>=0);sum+=phase.at("ms").get<double>();}
            // Legacy output uses default stream precision; account for decimal rounding.
            CHECK(std::abs(sum-result.at("startup_ms").get<double>())<=std::max(.05,result.at("startup_ms").get<double>()*.00001));
        } else CHECK(result.size()==5);
    }
#else
    SKIP("Windows measurement contract");
#endif
}
