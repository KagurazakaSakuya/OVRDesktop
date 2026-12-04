#pragma once
#include "Localization.h"

namespace desktop::windowtext {
enum class Text { Home, Settings, Exit, Ready, Starting, WaitingSteamVR, WaitingHeadset, Error,
    Gesture, GestureDetail, Saved, Controls, Picture, SteamVR, Background, Touch,
    AdminAccess, AdminHelp, AdminDisabled, AdminStarting, AdminEnabled, AdminNeeded, Authorize, Disable, Language, Automatic, ShowWindow,
    Integration, Startup, Notifications, Restart, Processing, EnabledState, DisabledState, RestartNeeded, Unavailable, SetupFailed, Count };
inline constexpr std::array<std::array<const wchar_t*,size_t(Text::Integration)>,size_t(i18n::Language::Count)> BaseStrings{{
    {{L"Home",L"Settings",L"Exit",L"Ready",L"Starting…",L"Waiting for SteamVR",L"Connect your headset",L"Unable to start",L"Double-press both grip buttons together",L"Show or hide your desktop in VR.",L"Changes are saved automatically",L"POINTER",L"DISPLAY",L"SteamVR desktop overlay",L"Closing this window keeps your VR desktop running.",L"Touch mode",L"Administrator window access",L"Authorize only if you need to control administrator windows.",L"Off by default",L"Waiting for Windows authorization…",L"Authorized",L"Authorization needed or canceled",L"Authorize",L"Disable",L"Language",L"Automatic (system)",L"Show window"}},
    {{L"主页",L"设置",L"退出软件",L"已准备就绪",L"正在启动…",L"等待 SteamVR 启动",L"请连接头显",L"暂时无法启动",L"两只手柄同时双击握持键呼出桌面",L"再次双击，即可隐藏桌面。",L"修改后自动保存",L"指针操作",L"显示画质",L"SteamVR 桌面叠加层",L"关闭此窗口后，VR 桌面仍会继续运行。",L"触摸模式",L"管理员窗口操作",L"需要操作管理员窗口时，再点击授权。",L"默认关闭",L"正在等待 Windows 授权…",L"已授权",L"需要授权或授权已取消",L"授权启用",L"关闭",L"语言",L"自动检测系统语言",L"显示窗口"}},
    {{L"主頁",L"設定",L"結束軟體",L"已準備就緒",L"正在啟動…",L"等待 SteamVR 啟動",L"請連接頭戴裝置",L"暫時無法啟動",L"同時按兩下兩支控制器的握持鍵，顯示桌面",L"再次按兩下，即可隱藏桌面。",L"變更後自動儲存",L"指標操作",L"顯示畫質",L"SteamVR 桌面疊加層",L"關閉此視窗後，VR 桌面仍會繼續執行。",L"觸控模式",L"管理員視窗操作",L"需要操作管理員視窗時，再按授權。",L"預設關閉",L"正在等待 Windows 授權…",L"已授權",L"需要授權或授權已取消",L"授權啟用",L"關閉",L"語言",L"自動偵測系統語言",L"顯示視窗"}},
    {{L"ホーム",L"設定",L"終了",L"準備完了",L"起動中…",L"SteamVR の起動を待機中",L"ヘッドセットを接続してください",L"起動できません",L"左右のグリップボタンを同時に2回押す",L"VR デスクトップの表示と非表示を切り替えます。",L"変更は自動的に保存されます",L"ポインター",L"画質",L"SteamVR デスクトップオーバーレイ",L"このウィンドウを閉じても VR デスクトップは動作します。",L"タッチモード",L"管理者ウィンドウの操作",L"管理者ウィンドウを操作する場合に許可してください。",L"初期設定では無効",L"Windows の許可を待機中…",L"許可済み",L"許可が必要、またはキャンセルされました",L"許可する",L"無効にする",L"言語",L"自動（システム言語）",L"ウィンドウを表示"}},
    {{L"홈",L"설정",L"종료",L"준비 완료",L"시작 중…",L"SteamVR 시작 대기 중",L"헤드셋을 연결하세요",L"시작할 수 없습니다",L"양쪽 그립 버튼을 동시에 두 번 누르세요",L"VR 데스크톱을 표시하거나 숨깁니다.",L"변경 사항은 자동으로 저장됩니다",L"포인터",L"화질",L"SteamVR 데스크톱 오버레이",L"이 창을 닫아도 VR 데스크톱은 계속 실행됩니다.",L"터치 모드",L"관리자 창 제어",L"관리자 창을 제어해야 할 때만 권한을 허용하세요.",L"기본값: 꺼짐",L"Windows 권한 승인 대기 중…",L"권한 승인됨",L"권한 승인이 필요하거나 취소됨",L"권한 허용",L"끄기",L"언어",L"자동 (시스템 언어)",L"창 표시"}},
    {{L"Start",L"Einstellungen",L"Beenden",L"Bereit",L"Wird gestartet…",L"Warten auf SteamVR",L"Headset verbinden",L"Start nicht möglich",L"Beide Grifftasten gleichzeitig zweimal drücken",L"Den Desktop in VR ein- oder ausblenden.",L"Änderungen werden automatisch gespeichert",L"ZEIGER",L"ANZEIGE",L"SteamVR-Desktop-Overlay",L"Nach dem Schließen läuft der VR-Desktop weiter.",L"Touchmodus",L"Administratorfenster bedienen",L"Nur zum Bedienen von Administratorfenstern autorisieren.",L"Standardmäßig aus",L"Warten auf Windows-Autorisierung…",L"Autorisiert",L"Autorisierung nötig oder abgebrochen",L"Autorisieren",L"Deaktivieren",L"Sprache",L"Automatisch (System)",L"Fenster anzeigen"}},
    {{L"Accueil",L"Paramètres",L"Quitter",L"Prêt",L"Démarrage…",L"En attente de SteamVR",L"Connectez votre casque",L"Démarrage impossible",L"Appuyez deux fois sur les deux boutons de prise en même temps",L"Afficher ou masquer votre bureau en VR.",L"Les modifications sont enregistrées automatiquement",L"POINTEUR",L"AFFICHAGE",L"Bureau superposé SteamVR",L"Fermer cette fenêtre laisse le bureau VR actif.",L"Mode tactile",L"Accès aux fenêtres administrateur",L"Autorisez uniquement pour contrôler les fenêtres administrateur.",L"Désactivé par défaut",L"En attente de l’autorisation Windows…",L"Autorisé",L"Autorisation requise ou annulée",L"Autoriser",L"Désactiver",L"Langue",L"Automatique (système)",L"Afficher la fenêtre"}},
    {{L"Inicio",L"Ajustes",L"Salir",L"Listo",L"Iniciando…",L"Esperando a SteamVR",L"Conecta el visor",L"No se puede iniciar",L"Pulsa dos veces ambos botones de agarre a la vez",L"Mostrar u ocultar el escritorio en VR.",L"Los cambios se guardan automáticamente",L"PUNTERO",L"PANTALLA",L"Escritorio superpuesto de SteamVR",L"Al cerrar esta ventana, el escritorio VR sigue activo.",L"Modo táctil",L"Control de ventanas de administrador",L"Autoriza solo si necesitas controlar ventanas de administrador.",L"Desactivado por defecto",L"Esperando autorización de Windows…",L"Autorizado",L"Autorización necesaria o cancelada",L"Autorizar",L"Desactivar",L"Idioma",L"Automático (sistema)",L"Mostrar ventana"}},
}};
inline constexpr std::array<std::array<const wchar_t*,10>,size_t(i18n::Language::Count)> IntegrationStrings{{
    {{L"Startup & access",L"Start with SteamVR",L"Windows notifications",L"Restart app",L"Working…",L"Enabled",L"Disabled",L"Restart to apply",L"Unavailable on this system",L"Setup failed; try again"}},
    {{L"启动与权限",L"随 SteamVR 启动",L"Windows 通知",L"重启软件",L"正在处理…",L"已开启",L"已关闭",L"重启软件后生效",L"此系统暂不支持",L"设置失败，请重试"}},
    {{L"啟動與權限",L"隨 SteamVR 啟動",L"Windows 通知",L"重新啟動",L"正在處理…",L"已開啟",L"已關閉",L"重新啟動後生效",L"此系統暫不支援",L"設定失敗，請重試"}},
    {{L"起動と権限",L"SteamVR と同時に起動",L"Windows 通知",L"再起動",L"処理中…",L"有効",L"無効",L"再起動後に適用",L"このシステムでは利用不可",L"設定に失敗、再試行してください"}},
    {{L"시작 및 권한",L"SteamVR와 함께 시작",L"Windows 알림",L"다시 시작",L"처리 중…",L"켜짐",L"꺼짐",L"다시 시작하면 적용",L"이 시스템에서 사용 불가",L"설정 실패, 다시 시도하세요"}},
    {{L"Start und Zugriff",L"Mit SteamVR starten",L"Windows-Benachrichtigungen",L"Neu starten",L"Wird verarbeitet…",L"Aktiviert",L"Deaktiviert",L"Neustart erforderlich",L"Auf diesem System nicht verfügbar",L"Einrichtung fehlgeschlagen"}},
    {{L"Démarrage et accès",L"Démarrer avec SteamVR",L"Notifications Windows",L"Redémarrer",L"Traitement…",L"Activé",L"Désactivé",L"Redémarrage nécessaire",L"Indisponible sur ce système",L"Configuration échouée"}},
    {{L"Inicio y permisos",L"Iniciar con SteamVR",L"Notificaciones de Windows",L"Reiniciar",L"Procesando…",L"Activado",L"Desactivado",L"Reinicia para aplicar",L"No disponible en este sistema",L"La configuración falló"}},
}};
inline constexpr auto Strings=[] {
    std::array<std::array<const wchar_t*,size_t(Text::Count)>,size_t(i18n::Language::Count)> result{};
    for(size_t language=0;language<result.size();++language) {
        for(size_t text=0;text<BaseStrings[language].size();++text) result[language][text]=BaseStrings[language][text];
        for(size_t text=0;text<IntegrationStrings[language].size();++text) result[language][BaseStrings[language].size()+text]=IntegrationStrings[language][text];
    }
    return result;
}();
inline const wchar_t* get(Text text) { return Strings[size_t(i18n::language())][size_t(text)]; }
}
