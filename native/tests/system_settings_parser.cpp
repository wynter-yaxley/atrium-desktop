#include "shell/system_search.h"

#include <gtest/gtest.h>
#include <shlwapi.h>
#include <winrt/base.h>

#include <string>

using namespace atrium;
using namespace atrium::system_search_detail;

namespace {

std::vector<CatalogApp> Parse(const std::string& body, const SettingNames& names = {})
{
    const std::string xml = "<PCSettings>" + body + "</PCSettings>";
    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), UINT(xml.size())));
    return ReadSettingsXml(stream.get(), names, L"C:\\Windows");
}

std::string Entry(const std::string& file, const std::string& identity, const std::string& description)
{
    return "<SearchableContent><Filename>" + file + "</Filename><SettingIdentity>" + identity + "</SettingIdentity><SettingInformation><Description>" +
           description + "</Description></SettingInformation></SearchableContent>";
}

std::string NodePage(const std::string& page, const std::string& group = {})
{
    return "<SettingPaths><Path><Node Type=\"Page\">" + page + "</Node>" + (group.empty() ? "" : "<Node Type=\"Group\">" + group + "</Node>") +
           "</Path></SettingPaths>";
}

} // namespace

TEST(SystemSettingsParserTest, SecurityPagesUseTheirOwnProtocolAndStaySearchable)
{
    const auto apps = Parse(Entry("AAA_SettingsPageSecurityVirusThreat", NodePage("SettingsPageSecurityVirusThreat"), "病毒和威胁防护") +
                            Entry("AAA_SettingsPageSecurityDeviceProtection", NodePage("SettingsPageSecurityDeviceProtection"), "设备保护"));
    ASSERT_EQ(apps.size(), 2U);
    for (const auto& app : apps) {
        const bool threat = app.name == L"病毒和威胁防护";
        EXPECT_TRUE(IsPrimarySystemSearchApp(app));
        const auto request = CatalogLaunchRequest(app);
        EXPECT_EQ(request.kind, LaunchTargetKind::Uri);
        EXPECT_EQ(request.target, threat ? L"windowsdefender://threat" : L"windowsdefender://devicesecurity");
        EXPECT_TRUE(AppCatalog::MatchesPrepared(app, AppCatalog::PrepareQuery(threat ? L"Virus & threat protection" : L"Device security")));
    }
}

TEST(SystemSettingsParserTest, APageOpensByItsPublicUri)
{
    const auto apps = Parse(Entry("AAA_SettingsPageNetworkProxy", NodePage("SettingsPageNetworkProxy"), "Proxy"));
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_EQ(apps[0].id, L"system-setting:AAA_SettingsPageNetworkProxy");
    EXPECT_EQ(apps[0].name, L"Proxy") << "Windows' own name for the page";
    const auto request = CatalogLaunchRequest(apps[0]);
    EXPECT_EQ(request.kind, LaunchTargetKind::Uri);
    EXPECT_EQ(request.target, L"ms-settings:network-proxy");
    EXPECT_TRUE(request.parameters.empty()) << "no private page= activation";
}

TEST(SystemSettingsParserTest, LegacyPageIdFormatIsRead)
{
    const auto apps = Parse(Entry("AAA_SettingsPageAudio", "<SettingPaths><Path><PageID>SettingsPageAudio</PageID></Path></SettingPaths>", "Sound"));
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_EQ(apps[0].target, L"ms-settings:sound");
    const auto direct = Parse(Entry("AAA_SettingsPageAudio", "<PageID>SettingsPageAudio</PageID>", "Sound"));
    ASSERT_EQ(direct.size(), 1u) << "a direct PageID without SettingPaths";
}

TEST(SystemSettingsParserTest, SwitchesInsideAPageAreNotOffered)
{
    const auto apps = Parse(Entry("AAA_Proxy_Automatic_Config_Group", NodePage("SettingsPageNetworkProxy", "Proxy_Automatic_Config_Group"), "Change proxy"));
    EXPECT_TRUE(apps.empty()) << "a group has no public way in";
}

TEST(SystemSettingsParserTest, APageWithoutAPublicUriIsNotOffered)
{
    EXPECT_TRUE(Parse(Entry("AAA_SettingsPageA9", NodePage("SettingsPageA9"), "Recall")).empty());
}

TEST(SystemSettingsParserTest, TheActiveIndexNamesThePage)
{
    const SettingNames names{true, {{L"AAA_SettingsPageAudio", {L"声音设置"}}}};
    const auto apps = Parse(Entry("AAA_SettingsPageAudio", NodePage("SettingsPageAudio"), "Sound"), names);
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_EQ(apps[0].name, L"声音设置");
}

TEST(SystemSettingsParserTest, ANumberedEntryNamesAPageTheIndexLacks)
{
    const SettingNames names{true, {{L"AAA_SettingsPageAudio-2", {L"声音"}}}};
    const auto apps =
        Parse(Entry("AAA_SettingsPageAudio", NodePage("SettingsPageAudio"), "") + Entry("AAA_SettingsPageAudio-2", NodePage("SettingsPageAudio"), ""), names);
    ASSERT_EQ(apps.size(), 1u);
    EXPECT_EQ(apps[0].name, L"声音");
    const auto exact = Parse(Entry("AAA_SettingsPageAudio-2", NodePage("SettingsPageAudio"), "Second") +
                             Entry("AAA_SettingsPageAudio", NodePage("SettingsPageAudio"), "Sound"));
    ASSERT_EQ(exact.size(), 1u);
    EXPECT_EQ(exact[0].name, L"Sound") << "the page's own entry wins over a numbered one";
}

TEST(SystemSettingsParserTest, AnUnnamedPageIsNotOffered) { EXPECT_TRUE(Parse(Entry("AAA_SettingsPageAudio", NodePage("SettingsPageAudio"), "")).empty()); }

TEST(SystemSettingsParserTest, APageWhoseIdExtendsAnotherDoesNotNameIt)
{
    const auto apps = Parse(Entry("AAA_SettingsPageDevicesTouchpad", NodePage("SettingsPageDevices"), "Touchpad"));
    EXPECT_TRUE(apps.empty());
}

TEST(SystemSettingsParserTest, UnsafeOrBrokenXmlPublishesNothing)
{
    const std::string whole = Entry("AAA_SettingsPageAudio", NodePage("SettingsPageAudio"), "Sound");
    EXPECT_TRUE(Parse(whole.substr(0, whole.size() - 10)).empty()) << "a malformed index publishes nothing";
    winrt::com_ptr<IStream> stream;
    const std::string dtd = "<!DOCTYPE a [<!ENTITY x SYSTEM 'file:///C:/secret'>]><PCSettings>&x;</PCSettings>";
    stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(dtd.data()), UINT(dtd.size())));
    EXPECT_TRUE(ReadSettingsXml(stream.get(), {}, L"C:\\Windows").empty()) << "external entities are prohibited";
}
