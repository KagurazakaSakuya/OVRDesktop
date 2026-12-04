#pragma once
#include "../src/Settings.h"

void testLanguagePreferences() {
    using namespace desktop::i18n;
    const auto path=std::filesystem::temp_directory_path()/(L"ovrdesktop-language-test-"+std::to_wstring(GetCurrentProcessId())+L".ini");
    struct Cleanup {
        std::filesystem::path path;
        Language previous;
        ~Cleanup() {
            setLanguageChoice(int(previous)+1);
            std::error_code ignored;
            std::filesystem::remove(path,ignored);
        }
    } cleanup{path,language()};
    std::filesystem::remove(path);
    require(Settings::load(path).languageChoice==0,"missing language preference follows the system");
    require(languageChoiceFromCode(L"unknown-language")==0,"unsupported manual language falls back to automatic");
    require(languageChoiceFromCode(L"")==0,"empty manual language falls back to automatic");
    require(languageChoiceFromCode(L"ZH_cn")==2,"language preference parsing accepts case and locale separators");
    require(languageChoiceFromCode(L"ZH_tw")==3,"traditional Chinese preference remains distinct");
    require(std::wstring_view(languageCode(-1))==L"auto" && std::wstring_view(languageCode(100))==L"auto","invalid saved language index is automatic");
    for(size_t i=0;i<LanguageOptionCodes.size();++i) {
        require(languageChoiceFromCode(LanguageOptionCodes[i])==int(i),"language code roundtrips every supported choice");
        Settings settings;
        settings.languageChoice=int(i);
        require(settings.savePanel(path),"save selected language");
        require(Settings::load(path).languageChoice==int(i),"selected language survives restart");
        wchar_t stored[128]{};
        GetPrivateProfileStringW(L"interface",L"language",L"",stored,DWORD(std::size(stored)),path.c_str());
        require(std::wstring_view(stored)==LanguageOptionCodes[i],"language is persisted using a stable locale code");
        if(i>0) {
            require(NativeLanguageNames[i-1] && wcslen(NativeLanguageNames[i-1])>0,"every selectable language has a native name");
            setLanguageChoice(int(i));
            require(language()==Language(i-1),"manual language changes the active translations immediately");
            for(int automatic=0;automatic<int(Language::Count);++automatic)
                require(resolveLanguageChoice(int(i),Language(automatic))==Language(i-1),"manual preference overrides every supported system language");
        }
    }
    for(int automatic=0;automatic<int(Language::Count);++automatic) {
        require(resolveLanguageChoice(0,Language(automatic))==Language(automatic),"automatic selection follows the detected display language");
        require(resolveLanguageChoice(99,Language(automatic))==Language(automatic),"invalid choice resolves to the automatic language");
    }
    require(resolveLanguageChoice(0,Language::Count)==Language::English,"unknown system language defaults to English");
    setLanguageChoice(1);
    setLanguageChoice(0);
    require(language()==automaticLanguage(),"returning to automatic restores cached system language");
    setLanguageChoice(-1);
    require(language()==automaticLanguage(),"invalid effective selection uses system language");

    require(WritePrivateProfileStringW(L"interface",L"language",L"unsupported",path.c_str())!=FALSE,"write unsupported persisted choice");
    require(Settings::load(path).languageChoice==0,"unknown persisted locale safely loads as automatic");
    require(WritePrivateProfileStringW(L"input",L"administrator_opt_in",L"1",path.c_str())!=FALSE,"seed administrator preference");
    require(WritePrivateProfileStringW(L"input",L"administrator_helper",L"1",path.c_str())!=FALSE,"seed helper preference");
    require(WritePrivateProfileStringW(L"capture",L"monitor",L"2",path.c_str())!=FALSE,"seed unrelated capture preference");
    require(WritePrivateProfileStringW(L"screen",L"width_m",L"2.7",path.c_str())!=FALSE,"seed unrelated screen preference");
    Settings settings=Settings::load(path);
    settings.languageChoice=4;
    require(settings.savePanel(path),"save language while retaining unrelated configuration");
    require(GetPrivateProfileIntW(L"input",L"administrator_opt_in",0,path.c_str())==1,"language save preserves explicit administrator authorization");
    require(GetPrivateProfileIntW(L"input",L"administrator_helper",0,path.c_str())==1,"language save preserves administrator helper mode");
    require(Settings::load(path).monitor==2,"language save preserves capture monitor");
    expectNear(Settings::load(path).width,2.7f,"language save preserves screen width");
    settings.languageChoice=7;
    settings.touchMode=false;
    require(settings.saveInteraction(path),"save VR input preferences");
    require(Settings::load(path).languageChoice==4,"interaction-only save cannot clobber the language preference");
    require(!Settings::load(path).touchMode,"interaction save still persists its own input preference");
}
