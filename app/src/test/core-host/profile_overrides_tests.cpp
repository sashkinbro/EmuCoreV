// Per-game profile semantics of the native core (config/profile_overrides.h): only the fields listed in
// user-overrides leave the global settings; a legacy profile pins only the renderer and the GPU index.

#include <config/profile_overrides.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace {

// Same member names and types as config::Config::CurrentConfig for every table field.
struct Current {
    bool cpu_opt = true;
    std::vector<std::string> lle_modules;
    int audio_volume = 100;
    bool ngs_enable = true;
    bool pstv_mode = false;
    int gpu_idx = 0;
    float resolution_multiplier = 1.0f;
    int msaa_samples_override = 1;
    std::string memory_mapping = "page-table";
    bool high_accuracy = false;
    std::string screen_filter = "Bilinear";
    std::string frame_generation = "off";
    bool v_sync = true;
    int anisotropic_filtering = 1;
    bool async_pipeline_compilation = true;
    bool show_compile_shaders = false;
    bool import_textures = false;
    bool export_textures = false;
    bool export_as_png = true;
    bool shader_cache = true;
    std::string aspect_ratio = "auto";
    int file_loading_delay = 0;
    bool psn_signed_in = false;
    int sys_button = 1;
    int sys_lang = 1;
    int sys_date_format = 0;
    int sys_time_format = 0;
    std::vector<uint64_t> ime_langs = { 4 };
    bool log_active_shaders = false;
    bool validation_layer = false;
};

// The names of the fields of the table that differ.
std::set<std::string> changed(const Current &before, const Current &after) {
    std::set<std::string> names;
    const auto compare = [&](const char *name, const char *, const char *, const auto &a, const auto &b) {
        if (a != b)
            names.emplace(name);
    };
    config::profile_overrides::visit_shared_fields(compare, before, after);
    config::profile_overrides::visit_native_fields(compare, before, after);
    return names;
}

// Another value than the default one.
void alter(bool &v) { v = !v; }
void alter(int &v) { v += 3; }
void alter(float &v) { v += 1.5f; }
void alter(std::string &v) { v += "-x"; }

// An old profile written with stale values for options whose defaults have since changed.
constexpr const char *STALE_FIELDS = R"(<config>
  <core><lle-modules><module>libnet</module></lle-modules></core>
  <cpu cpu-opt="false"/>
  <gpu backend-renderer="OpenGL" gpu-idx="1" texture-cache="false" async-pipeline-compilation="false"
       accurate-thread-scheduling="true" resolution-multiplier="2"
       anisotropic-filtering="16" v-sync="false" shader-cache="false"/>
  <audio audio-volume="10"/>
)";

pugi::xml_node load(pugi::xml_document &doc, const std::string &own) {
    const std::string text = std::string(STALE_FIELDS) + own + "</config>";
    EXPECT_TRUE(doc.load_string(text.c_str()));
    return doc.child("config");
}

TEST(ProfileOverrides, OnlyListedFieldsLeaveTheGlobalSettings) {
    pugi::xml_document doc;
    Current out;
    config::profile_overrides::apply(out, load(doc, R"(<emucorev user-overrides="audioVolume, anisotropicFiltering,unknownName"/>)"));
    EXPECT_EQ(out.audio_volume, 10);
    EXPECT_EQ(out.anisotropic_filtering, 16);
    const Current global;
    EXPECT_EQ(out.async_pipeline_compilation, global.async_pipeline_compilation);
    EXPECT_EQ(out.gpu_idx, global.gpu_idx);
    EXPECT_TRUE(out.lle_modules.empty());
    EXPECT_EQ(out.cpu_opt, global.cpu_opt);
}

TEST(ProfileOverrides, EmptyListPinsNothing) {
    pugi::xml_document doc;
    Current out;
    config::profile_overrides::apply(out, load(doc, R"(<emucorev user-overrides=""/>)"));
    EXPECT_EQ(changed(Current{}, out).size(), 0u);
}

TEST(ProfileOverrides, LegacyProfilePinsOnlyTheGpuIndex) {
    pugi::xml_document doc;
    Current out;
    config::profile_overrides::apply(out, load(doc, R"(<emucorev gpu-driver-mode="global"/>)"));
    EXPECT_EQ(out.gpu_idx, 1);
    EXPECT_EQ(changed(Current{}, out), (std::set<std::string>{ "gpuIdx" }));

    pugi::xml_document bare;
    Current no_own_section;
    config::profile_overrides::apply(no_own_section, load(bare, ""));
    EXPECT_EQ(changed(Current{}, no_own_section), (std::set<std::string>{ "gpuIdx" }));
}

TEST(ProfileOverrides, EveryFieldOfTheTableIsRead) {
    Current wanted;
    pugi::xml_document doc;
    auto root = doc.append_child("config");
    std::string names = "lleModules,imeLangs";
    const auto write = [&](const char *name, const char *section, const char *attribute, auto &member) {
        alter(member);
        auto node = root.child(section) ? root.child(section) : root.append_child(section);
        if constexpr (requires { member.c_str(); })
            node.append_attribute(attribute) = member.c_str();
        else
            node.append_attribute(attribute) = member;
        names += std::string(",") + name;
    };
    config::profile_overrides::visit_shared_fields(write, wanted);
    config::profile_overrides::visit_native_fields(write, wanted);
    auto modules = root.append_child("core").append_child("lle-modules");
    for (const char *module : { "libnet", "libnetctl" })
        modules.append_child("module").text() = module;
    auto langs = root.child("system").append_child("ime-langs");
    for (const int lang : { 1, 2 })
        langs.append_child("lang").text() = lang;
    root.append_child("emucorev").append_attribute("user-overrides") = names.c_str();

    Current out;
    config::profile_overrides::apply(out, root);
    EXPECT_EQ(changed(wanted, out), std::set<std::string>{});
    EXPECT_EQ(changed(Current{}, out).size() + 2, config::profile_overrides::decode(names).size());
    EXPECT_EQ(out.lle_modules, (std::vector<std::string>{ "libnet", "libnetctl" }));
    EXPECT_EQ(out.ime_langs, (std::vector<uint64_t>{ 1, 2 }));
}

TEST(ProfileOverrides, TheOldStretchSwitchIsAProportionNow) {
    const auto of = [](const char *stretch, const char *names) {
        pugi::xml_document doc;
        EXPECT_TRUE(doc.load_string((std::string("<config><emulator ") + stretch + "/><emucorev user-overrides=\"" + names + "\"/></config>").c_str()));
        Current out;
        out.aspect_ratio = "4-3"; // the general setting
        config::profile_overrides::apply(out, doc.child("config"));
        return out.aspect_ratio;
    };
    EXPECT_EQ(of("stretch-the-display-area=\"true\"", "stretchDisplayArea"), "stretch");
    EXPECT_EQ(of("stretch-the-display-area=\"false\"", "stretchDisplayArea"), "auto");
    EXPECT_EQ(of("stretch-the-display-area=\"true\"", ""), "4-3");
    EXPECT_EQ(of("stretch-the-display-area=\"true\" aspect-ratio=\"21-9\"", "aspectRatio,stretchDisplayArea"), "21-9");
}

} // namespace
