#pragma once
#include <Windows.h>
#include <array>
#include <atomic>
#include <string>
#include <string_view>
#include <cwctype>
#include <cwchar>
#include <algorithm>
#include <cstdlib>

namespace desktop::i18n {
enum class Language { English, SimplifiedChinese, TraditionalChinese, Japanese, Korean, German, French, Spanish, Count };
enum class Text { Touch, Mouse, Pinned, Pin, Keyboard, Stabilize, StabilizeOff, Less, More, Recenter, HudOn, Hud, KeyboardTitle, Locked, ReleaseModifiers, Backspace, Enter, InputLanguage, Ime, Space, Close, ReleaseAll, Lock, Held, Notification, PermissionTitle, PermissionBody, Settings, DisablePointer, EnablePointer, Radius, Smoothing, Resolution, Refresh, RenderScale, Native, On, Off, Output, Copy, Paste, Automatic, KeyboardExpand, KeyboardCollapse, KeyboardSmaller, KeyboardLarger, KeyboardNavigation, Count };
inline Language fromLocale(std::wstring_view name) {
    std::wstring locale(name);
    for(auto& c:locale) { c=wchar_t(std::towlower(c)); if(c==L'_') c=L'-'; }
    const auto separator=locale.find(L'-');
    const auto primary=locale.substr(0,separator);
    if(primary==L"zh") {
        if(locale.find(L"-hans")!=std::wstring::npos) return Language::SimplifiedChinese;
        if(locale.find(L"-hant")!=std::wstring::npos || locale==L"zh-tw" || locale==L"zh-hk" || locale==L"zh-mo") return Language::TraditionalChinese;
        return Language::SimplifiedChinese;
    }
    if(primary==L"ja") return Language::Japanese;
    if(primary==L"ko") return Language::Korean;
    if(primary==L"de") return Language::German;
    if(primary==L"fr") return Language::French;
    if(primary==L"es") return Language::Spanish;
    return Language::English;
}
inline Language detectLanguage() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    // Use Windows display language rather than regional date/number formatting.
    if(LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(),SORT_DEFAULT),name,LOCALE_NAME_MAX_LENGTH,0)) return fromLocale(name);
    return Language::English;
}
inline constexpr std::array<const wchar_t*,size_t(Language::Count)+1> LanguageOptionCodes{{
    L"auto",L"en",L"zh-CN",L"zh-TW",L"ja",L"ko",L"de",L"fr",L"es"
}};
inline constexpr std::array<const wchar_t*,size_t(Language::Count)> NativeLanguageNames{{
    L"English",L"简体中文",L"繁體中文",L"日本語",L"한국어",L"Deutsch",L"Français",L"Español"
}};
inline int languageChoiceFromCode(std::wstring_view code) {
    std::wstring normalized(code);
    for(auto& c:normalized) { c=wchar_t(std::towlower(c)); if(c==L'_') c=L'-'; }
    for(size_t i=0;i<LanguageOptionCodes.size();++i) {
        std::wstring candidate(LanguageOptionCodes[i]);
        for(auto& c:candidate) c=wchar_t(std::towlower(c));
        if(normalized==candidate) return int(i);
    }
    return 0;
}
inline const wchar_t* languageCode(int choice) {
    return LanguageOptionCodes[choice>0 && size_t(choice)<LanguageOptionCodes.size()?size_t(choice):0];
}
inline Language resolveLanguageChoice(int choice,Language automatic) {
    if(choice>0 && size_t(choice)<LanguageOptionCodes.size()) return Language(choice-1);
    return size_t(automatic)<size_t(Language::Count)?automatic:Language::English;
}
inline Language automaticLanguage() { static const Language value=detectLanguage(); return value; }
inline std::atomic<Language>& effectiveLanguage() {
    static std::atomic<Language> value{automaticLanguage()};
    return value;
}
inline void setLanguageChoice(int choice) {
    effectiveLanguage().store(resolveLanguageChoice(choice,automaticLanguage()),std::memory_order_relaxed);
}
inline Language language() { return effectiveLanguage().load(std::memory_order_relaxed); }
inline constexpr std::array<std::array<const wchar_t*,size_t(Text::Settings)>,size_t(Language::Count)> Translations{{
    {{L"Touch", L"Mouse", L"Pinned", L"Pin", L"Keyboard", L"Stabilize", L"Stabilize off", L"Stabilize −", L"Stabilize +", L"Recenter", L"HUD on", L"HUD lock", L"OVR Desktop · Keyboard", L"Locked", L"Release physical keyboard keys", L"Backspace", L"Enter", L"Input lang.", L"IME", L"Space", L"Close", L"Release all", L"Lock", L"Held: ", L"Notification", L"OVR Desktop · Notification access", L"Show new notifications in VR while the desktop is hidden.\nNotification contents stay in memory only. Select Allow in the Windows prompt."}},
    {{L"触摸模式", L"鼠标模式", L"已固定", L"固定", L"键盘", L"防抖", L"防抖 关", L"防抖 −", L"防抖 +", L"重新定位", L"HUD 已开", L"HUD 固定", L"OVR Desktop · 键盘", L"已锁定", L"请松开实体键盘按键", L"退格", L"回车", L"切换输入法", L"中 / 英", L"空格", L"关闭", L"释放全部", L"锁定", L"已按住：", L"通知", L"OVR Desktop · 通知授权", L"桌面隐藏时，在 VR 中显示新通知的应用名和正文。\n通知内容仅保留在内存中。请在 Windows 提示中选择允许。"}},
    {{L"觸控模式", L"滑鼠模式", L"已固定", L"固定", L"鍵盤", L"防震", L"防震 關", L"防震 −", L"防震 +", L"重新定位", L"HUD 已開", L"HUD 固定", L"OVR Desktop · 鍵盤", L"已鎖定", L"請放開實體鍵盤按鍵", L"退格", L"Enter", L"切換輸入法", L"中 / 英", L"空白", L"關閉", L"全部放開", L"鎖定", L"已按住：", L"通知", L"OVR Desktop · 通知授權", L"桌面隱藏時，在 VR 中顯示新通知的應用程式名稱和內容。\n通知內容僅保留在記憶體中。請在 Windows 提示中選擇允許。"}},
    {{L"タッチ", L"マウス", L"固定中", L"固定", L"キーボード", L"手ぶれ補正", L"補正 オフ", L"補正 −", L"補正 +", L"位置をリセット", L"HUD オン", L"HUD 固定", L"OVR Desktop · キーボード", L"ロック中", L"実物のキーボードのキーを離してください", L"Backspace", L"Enter", L"入力言語", L"IME", L"スペース", L"閉じる", L"すべて解除", L"ロック", L"押下中：", L"通知", L"OVR Desktop · 通知へのアクセス", L"デスクトップ非表示中に、新しい通知のアプリ名と本文を VR に表示します。\n通知内容はメモリ内にのみ保持されます。Windows の確認画面で許可してください。"}},
    {{L"터치 모드", L"마우스 모드", L"고정됨", L"고정", L"키보드", L"떨림 보정", L"보정 끄기", L"보정 −", L"보정 +", L"위치 초기화", L"HUD 켜짐", L"HUD 고정", L"OVR Desktop · 키보드", L"잠김", L"실제 키보드의 키를 놓으세요", L"Backspace", L"Enter", L"입력 언어", L"IME", L"스페이스", L"닫기", L"모두 해제", L"잠금", L"누름: ", L"알림", L"OVR Desktop · 알림 접근", L"데스크톱이 숨겨져 있을 때 VR에 새 알림의 앱 이름과 내용을 표시합니다.\n알림 내용은 메모리에만 보관됩니다. Windows 요청에서 허용을 선택하세요."}},
    {{L"Touchmodus", L"Mausmodus", L"Fixiert", L"Fixieren", L"Tastatur", L"Glättung", L"Glättung aus", L"Glättung −", L"Glättung +", L"Zentrieren", L"HUD an", L"HUD fixieren", L"OVR Desktop · Tastatur", L"Gesperrt", L"Physische Tastaturtasten loslassen", L"Rücktaste", L"Eingabe", L"Eingabespr.", L"IME", L"Leertaste", L"Schließen", L"Alle lösen", L"Sperren", L"Gehalten: ", L"Mitteilung", L"OVR Desktop · Mitteilungszugriff", L"Neue Mitteilungen mit App-Namen und Inhalt in VR anzeigen, wenn der Desktop ausgeblendet ist.\nInhalte bleiben nur im Arbeitsspeicher. Im Windows-Dialog bitte Zulassen wählen."}},
    {{L"Tactile", L"Souris", L"Fixé", L"Fixer", L"Clavier", L"Stabilité", L"Stabilité dés.", L"Stabilité −", L"Stabilité +", L"Recentrer", L"HUD actif", L"Fixer HUD", L"OVR Desktop · Clavier", L"Verrouillé", L"Relâchez les touches du clavier physique", L"Retour", L"Entrée", L"Langue", L"IME", L"Espace", L"Fermer", L"Tout relâcher", L"Verrouiller", L"Maintenu : ", L"Notification", L"OVR Desktop · Accès aux notifications", L"Afficher les nouvelles notifications avec le nom de l’application et le contenu en VR lorsque le bureau est masqué.\nLe contenu reste uniquement en mémoire. Choisissez Autoriser dans la demande Windows."}},
    {{L"Táctil", L"Ratón", L"Fijado", L"Fijar", L"Teclado", L"Estabilizar", L"Estabil. des.", L"Estabil. −", L"Estabil. +", L"Recentrar", L"HUD activo", L"Fijar HUD", L"OVR Desktop · Teclado", L"Bloqueado", L"Suelta las teclas del teclado físico", L"Retroceso", L"Intro", L"Idioma", L"IME", L"Espacio", L"Cerrar", L"Soltar todo", L"Bloquear", L"Pulsado: ", L"Notificación", L"OVR Desktop · Acceso a notificaciones", L"Mostrar nuevas notificaciones con el nombre de la aplicación y el contenido en VR cuando el escritorio esté oculto.\nEl contenido solo se conserva en memoria. Selecciona Permitir en la solicitud de Windows."}},
}};
inline constexpr std::array<std::array<const wchar_t*,size_t(Text::Count)-size_t(Text::Settings)>,size_t(Language::Count)> SettingsTranslations{{
    {{L"Settings",L"Disable pointer",L"Enable pointer",L"Dead zone",L"Smoothing",L"Resolution",L"Refresh rate",L"Render scale",L"Native",L"On",L"Off",L"Output",L"Copy",L"Paste",L"Auto",L"More keys ›",L"‹ Fewer keys",L"Smaller −",L"Larger +",L"Navigation"}},
    {{L"设置",L"禁用指针",L"启用指针",L"防抖范围",L"平滑时间",L"分辨率",L"刷新率",L"渲染倍率",L"原生",L"开启",L"关闭",L"实际输出",L"复制",L"粘贴",L"自动",L"展开功能 ›",L"‹ 收起功能",L"缩小 −",L"放大 +",L"导航"}},
    {{L"設定",L"停用指標",L"啟用指標",L"防震範圍",L"平滑時間",L"解析度",L"更新率",L"渲染倍率",L"原生",L"開啟",L"關閉",L"實際輸出",L"複製",L"貼上",L"自動",L"展開功能 ›",L"‹ 收起功能",L"縮小 −",L"放大 +",L"導覽"}},
    {{L"設定",L"ポインター無効",L"ポインター有効",L"補正範囲",L"平滑化時間",L"解像度",L"更新頻度",L"描画倍率",L"ネイティブ",L"オン",L"オフ",L"出力",L"コピー",L"貼り付け",L"自動",L"キーを展開 ›",L"‹ キーを収納",L"縮小 −",L"拡大 +",L"ナビゲーション"}},
    {{L"설정",L"포인터 끄기",L"포인터 켜기",L"보정 범위",L"평활 시간",L"해상도",L"새로 고침",L"렌더 배율",L"기본",L"켜짐",L"꺼짐",L"출력",L"복사",L"붙여넣기",L"자동",L"기능 펼치기 ›",L"‹ 기능 접기",L"축소 −",L"확대 +",L"탐색"}},
    {{L"Einstellungen",L"Zeiger aus",L"Zeiger ein",L"Totzone",L"Glättungszeit",L"Auflösung",L"Bildrate",L"Renderfaktor",L"Nativ",L"An",L"Aus",L"Ausgabe",L"Kopieren",L"Einfügen",L"Automatisch",L"Mehr Tasten ›",L"‹ Weniger Tasten",L"Kleiner −",L"Größer +",L"Navigation"}},
    {{L"Paramètres",L"Désactiver pointeur",L"Activer pointeur",L"Zone morte",L"Lissage",L"Résolution",L"Fréquence",L"Échelle de rendu",L"Native",L"Activé",L"Désactivé",L"Sortie",L"Copier",L"Coller",L"Automatique",L"Plus de touches ›",L"‹ Moins de touches",L"Réduire −",L"Agrandir +",L"Navigation"}},
    {{L"Ajustes",L"Desactivar puntero",L"Activar puntero",L"Zona muerta",L"Suavizado",L"Resolución",L"Frecuencia",L"Escala de render",L"Nativa",L"Activado",L"Desactivado",L"Salida",L"Copiar",L"Pegar",L"Automático",L"Más teclas ›",L"‹ Menos teclas",L"Reducir −",L"Ampliar +",L"Navegación"}},
}};
inline const wchar_t* get(Text key,Language lang=language()) {
    const auto index=size_t(lang)<Translations.size()?size_t(lang):size_t(Language::English);
    if(size_t(key)>=size_t(Text::Count)) return L"";
    return size_t(key)<size_t(Text::Settings)?Translations[index][size_t(key)]:SettingsTranslations[index][size_t(key)-size_t(Text::Settings)];
}
inline std::wstring refreshRateLabel(bool automatic,float refreshHz,Language lang=language()) {
    wchar_t number[32]{}; swprintf_s(number,L"%.2f",double(refreshHz));
    std::wstring rate(number);
    while(!rate.empty() && rate.back()==L'0') rate.pop_back();
    if(!rate.empty() && rate.back()==L'.') rate.pop_back();
    rate+=L" Hz";
    return automatic?std::wstring(get(Text::Automatic,lang))+L" ("+rate+L")":rate;
}
inline const wchar_t* font(Language lang=language()) {
    switch(lang) {
    case Language::SimplifiedChinese: return L"Microsoft YaHei UI";
    case Language::TraditionalChinese: return L"Microsoft JhengHei UI";
    case Language::Japanese: return L"Yu Gothic UI";
    case Language::Korean: return L"Malgun Gothic";
    default: return L"Segoe UI";
    }
}
// Fit localized labels inside existing hit targets without changing panel geometry.
inline void drawLabel(HDC dc,const wchar_t* label,RECT box,UINT flags) {
    const int saved=SaveDC(dc);
    SIZE size{}; GetTextExtentPoint32W(dc,label,int(wcslen(label)),&size);
    HFONT fitted=nullptr;
    const int available=box.right-box.left-8;
    if(size.cx>available && available>0) {
        LOGFONTW description{};
        GetObjectW(GetCurrentObject(dc,OBJ_FONT),sizeof(description),&description);
        description.lfHeight=-std::max(10,int(double(std::abs(description.lfHeight))*available/size.cx));
        fitted=CreateFontIndirectW(&description);
        if(fitted) SelectObject(dc,fitted);
    }
    DrawTextW(dc,label,-1,&box,flags|DT_NOPREFIX);
    RestoreDC(dc,saved);
    if(fitted) DeleteObject(fitted);
}
}
