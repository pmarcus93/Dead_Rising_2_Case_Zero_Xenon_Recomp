// The launcher's and the settings panel's strings in the game's subtitle language.
// See ui_strings.h for why and for the font limits that shape the spellings.
//
// Four columns — English, French, Italian, Spanish — in the order of the Xbox
// language IDs 1, 4, 6, 5 (part 99 measured which banks the disc carries).
// Rules the translations follow, because the 5x7 font enforces them:
//   * capitals only, no accents (ECHAP, RESOLUTION, ESPANOL);
//   * the text has to fit where it is drawn, at 12 px a character: 50 for a help line, 54
//     for a line in the launcher's box, and a label with its tag and value on one row.
//     tools/settings_menu_test.cpp lays every string out and fails on one that does not.
// A missing entry is a bug, so the table is indexed by the enum and sized by it:
// a new UiStr without its four strings fails to compile.
#include "ui_strings.h"

#include <cstdio>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include "settings.h"

namespace
{
struct Entry
{
    const char* en;
    const char* fr;
    const char* it;
    const char* es;
};

constexpr Entry kTable[] = {
    // Resolution
    {"RESOLUTION", "RESOLUTION", "RISOLUZIONE", "RESOLUCION"},
    // DisplayMode
    {"DISPLAY MODE", "MODE AFFICHAGE", "MODO SCHERMO", "MODO PANTALLA"},
    // VSync
    {"VSYNC", "VSYNC", "VSYNC", "VSYNC"},
    // FrameCap
    {"FRAME CAP", "LIMITE FPS", "LIMITE FPS", "LIMITE FPS"},
    // FieldOfView
    {"FIELD OF VIEW", "CHAMP DE VISION", "CAMPO VISIVO", "CAMPO DE VISION"},
    // MetalFx
    {"METALFX UPSCALING", "UPSCALING METALFX", "UPSCALING METALFX", "ESCALADO METALFX"},
    // Shadows
    {"SHADOWS", "OMBRES", "OMBRE", "SOMBRAS"},
    // ShadowBias
    {"SHADOW BIAS", "BIAIS OMBRES", "BIAS OMBRE", "SESGO SOMBRAS"},
    // Msaa
    {"MSAA", "MSAA", "MSAA", "MSAA"},
    // Brightness
    {"BRIGHTNESS", "LUMINOSITE", "LUMINOSITA", "BRILLO"},
    // ZombieDetail
    {"ZOMBIE DETAIL", "DETAIL ZOMBIES", "DETTAGLIO ZOMBI", "DETALLE ZOMBIS"},
    // WorldDetail
    {"WORLD DETAIL", "DETAIL DECOR", "DETTAGLIO MONDO", "DETALLE MUNDO"},
    // PadLayout
    {"CONTROLLER LAYOUT", "TYPE DE MANETTE", "TIPO DI CONTROLLER", "TIPO DE MANDO"},
    // MouseSensitivity
    {"MOUSE SENSITIVITY", "SENSIBILITE SOURIS", "SENSIBILITA MOUSE", "SENSIBILIDAD RATON"},
    // Subtitles
    {"SUBTITLES", "SOUS-TITRES", "SOTTOTITOLI", "SUBTITULOS"},
    // SkipIntroLogos
    {"SKIP INTRO LOGOS", "PASSER LES LOGOS INTRO", "SALTA LOGHI INTRO", "SALTAR LOGOS INTRO"},
    // PerfPanel
    {"PERFORMANCE PANEL", "INFOS PERFORMANCES", "INFO PRESTAZIONI", "PANEL RENDIMIENTO"},
    // PerfPanelCorner
    {"PANEL POSITION", "POSITION DES INFOS", "POSIZIONE INFO", "POSICION DEL PANEL"},
    // PerfPanelLayout
    {"PANEL LAYOUT", "FORME DES INFOS", "DISPOSIZIONE INFO", "FORMA DEL PANEL"},
    // PerfPanelOpacity
    {"PANEL OPACITY", "OPACITE DES INFOS", "OPACITA INFO", "OPACIDAD DEL PANEL"},
    // HelpResolution
    {"RENDER SIZE. LOWER RUNS FASTER",
     "TAILLE DU RENDU. PLUS BAS, PLUS RAPIDE",
     "DIMENSIONE DEL RENDER. PIU BASSA, PIU VELOCE",
     "TAMANO DE RENDER. MENOS ES MAS RAPIDO"},
    // HelpDisplayMode
    {"HOW THE GAME FILLS THE SCREEN",
     "COMMENT LE JEU OCCUPE L'ECRAN",
     "COME IL GIOCO OCCUPA LO SCHERMO",
     "COMO OCUPA EL JUEGO LA PANTALLA"},
    // HelpVSync
    {"STOPS TEARING. CAN ADD A LITTLE INPUT DELAY",
     "EVITE LES DECHIREMENTS. LEGER DELAI POSSIBLE",
     "EVITA IL TEARING. PUO DARE UN LIEVE RITARDO",
     "EVITA EL TEARING. PUEDE DAR ALGO DE RETRASO"},
    // HelpFrameCap
    {"HIGHEST FRAME RATE. THE LIST FITS YOUR SCREEN",
     "IMAGES PAR SECONDE MAX, SELON VOTRE ECRAN",
     "FPS MASSIMI, IN BASE AL TUO SCHERMO",
     "FPS MAXIMOS, SEGUN TU PANTALLA"},
    // HelpFieldOfView
    {"DEGREES WIDER OR NARROWER THAN THE ORIGINAL",
     "DEGRES EN PLUS OU EN MOINS QUE L'ORIGINAL",
     "GRADI IN PIU O IN MENO DELL'ORIGINALE",
     "GRADOS DE MAS O DE MENOS QUE EL ORIGINAL"},
    // HelpMetalFx
    {"UPSCALES TO THE WINDOW WITH APPLE METALFX",
     "AGRANDIT L'IMAGE A LA FENETRE AVEC METALFX",
     "INGRANDISCE L'IMMAGINE CON METALFX",
     "AMPLIA LA IMAGEN CON METALFX"},
    // HelpShadows
    {"SHADOW SHARPNESS. HIGHER COSTS GPU TIME",
     "NETTETE DES OMBRES. PLUS HAUT CHARGE LE GPU",
     "NITIDEZZA DELLE OMBRE. PIU ALTA, PIU GPU",
     "NITIDEZ DE LAS SOMBRAS. MAS ALTA, MAS GPU"},
    // HelpShadowBias
    {"LOWER KEEPS THIN SHADOWS. 1.00 IS THE ORIGINAL",
     "PLUS BAS GARDE LES OMBRES FINES. ORIGINAL: 1.00",
     "PIU BASSO TIENE LE OMBRE SOTTILI. ORIGINALE: 1.00",
     "MAS BAJO CONSERVA SOMBRAS FINAS. ORIGINAL: 1.00"},
    // HelpMsaa
    {"SMOOTHS JAGGED EDGES. HIGHER COSTS GPU TIME",
     "LISSE LES BORDS. PLUS HAUT CHARGE LE GPU",
     "AMMORBIDISCE I BORDI. PIU ALTO, PIU GPU",
     "SUAVIZA LOS BORDES. MAS ALTO, MAS GPU"},
    // HelpBrightness
    {"HIGHER IS BRIGHTER",
     "PLUS HAUT, PLUS CLAIR",
     "PIU ALTO, PIU LUMINOSO",
     "MAS ALTO, MAS CLARO"},
    // HelpZombieDetail
    {"ZOMBIE DETAIL AT DISTANCE. 1.0 IS THE ORIGINAL",
     "DETAIL DES ZOMBIES AU LOIN. ORIGINAL: 1.0",
     "DETTAGLIO ZOMBI IN LONTANANZA. ORIGINALE: 1.0",
     "DETALLE DE ZOMBIS LEJANOS. ORIGINAL: 1.0"},
    // HelpWorldDetail
    {"BUILDING DETAIL AT DISTANCE. 1.0 IS THE ORIGINAL",
     "DETAIL DU DECOR AU LOIN. ORIGINAL: 1.0",
     "DETTAGLIO EDIFICI IN LONTANANZA. ORIGINALE: 1.0",
     "DETALLE DE EDIFICIOS LEJANOS. ORIGINAL: 1.0"},
    // HelpPadLayout
    {"BUTTON NAMES SHOWN IN THE GAME. NOTHING MOVES",
     "NOMS DES BOUTONS AFFICHES. RIEN NE BOUGE",
     "NOMI DEI TASTI MOSTRATI. NULLA SI SPOSTA",
     "NOMBRES DE BOTONES EN PANTALLA. NADA SE MUEVE"},
    // HelpMouseSensitivity
    {"CAMERA SPEED WITH THE MOUSE",
     "VITESSE DE LA CAMERA A LA SOURIS",
     "VELOCITA DELLA TELECAMERA COL MOUSE",
     "VELOCIDAD DE LA CAMARA CON EL RATON"},
    // HelpSubtitles
    {"LANGUAGE OF THE GAME TEXT AND THESE MENUS",
     "LANGUE DES TEXTES DU JEU ET DE CES MENUS",
     "LINGUA DEI TESTI DEL GIOCO E DI QUESTI MENU",
     "IDIOMA DEL TEXTO DEL JUEGO Y DE ESTOS MENUS"},
    // HelpSkipIntroLogos
    {"STARTS AT THE TITLE SCREEN, WITHOUT THE LOGOS",
     "DEMARRE A L'ECRAN TITRE, SANS LES LOGOS",
     "PARTE DALLA SCHERMATA DEL TITOLO, SENZA LOGHI",
     "EMPIEZA EN LA PANTALLA DE TITULO, SIN LOGOS"},
    // HelpPerfPanel
    {"SHOWS THE FRAME RATE, CPU AND GPU LOAD. F6 TOO",
     "AFFICHE LES FPS ET LA CHARGE CPU ET GPU. OU F6",
     "MOSTRA FPS E CARICO DI CPU E GPU. ANCHE CON F6",
     "MUESTRA LOS FPS Y LA CARGA DE CPU Y GPU. O F6"},
    // HelpPerfPanelCorner
    {"THE CORNER THE PERFORMANCE PANEL SITS IN",
     "LE COIN OU S'AFFICHENT LES PERFORMANCES",
     "L'ANGOLO IN CUI APPAIONO LE PRESTAZIONI",
     "LA ESQUINA DEL PANEL DE RENDIMIENTO"},
    // HelpPerfPanelLayout
    {"THE READINGS UNDER THE GRAPH OR BESIDE IT",
     "LES CHIFFRES SOUS LE GRAPHIQUE OU A COTE",
     "I VALORI SOTTO IL GRAFICO O ACCANTO",
     "LOS DATOS DEBAJO DEL GRAFICO O AL LADO"},
    // HelpPerfPanelOpacity
    {"LOWER SHOWS MORE OF THE GAME BEHIND THE PANEL",
     "PLUS BAS LAISSE MIEUX VOIR LE JEU DERRIERE",
     "PIU BASSA LASCIA VEDERE MEGLIO IL GIOCO DIETRO",
     "MAS BAJA DEJA VER MEJOR EL JUEGO DETRAS"},
    // HelpTabDisplay
    {"WINDOW, FRAME RATE AND FIELD OF VIEW",
     "FENETRE, FPS ET CHAMP DE VISION",
     "FINESTRA, FPS E CAMPO VISIVO",
     "VENTANA, FPS Y CAMPO DE VISION"},
    // HelpTabGraphics
    {"SHADOWS, MSAA, BRIGHTNESS AND DETAIL",
     "OMBRES, MSAA, LUMINOSITE ET DETAIL",
     "OMBRE, MSAA, LUMINOSITA E DETTAGLIO",
     "SOMBRAS, MSAA, BRILLO Y DETALLE"},
    // HelpTabGame
    {"MOUSE, SUBTITLES AND INTRO LOGOS",
     "SOURIS, SOUS-TITRES ET LOGOS INTRO",
     "MOUSE, SOTTOTITOLI E LOGHI INTRO",
     "RATON, SUBTITULOS Y LOGOS INTRO"},
    // DefaultIs
    {"DEFAULT %s", "DEFAUT %s", "PREDEFINITO %s", "PREDETERMINADO %s"},
    // NowRunning
    {"NOW RUNNING %s", "EN COURS: %s", "IN USO: %s", "EN USO: %s"},
    // ScreenIs
    {"SCREEN %s", "ECRAN %s", "SCHERMO %s", "PANTALLA %s"},
    // AppliesNextLaunch
    {"APPLIES NEXT LAUNCH", "AU PROCHAIN LANCEMENT", "AL PROSSIMO AVVIO", "SE APLICA AL REINICIAR"},
    // NoEffectHere
    {"NO EFFECT AT THIS RESOLUTION",
     "SANS EFFET A CETTE RESOLUTION",
     "INATTIVO A QUESTA RISOLUZIONE",
     "SIN EFECTO A ESTA RESOLUCION"},
    // NeedsPerfPanel
    {"TURN THE PERFORMANCE PANEL ON FIRST",
     "ACTIVEZ D'ABORD LES INFOS PERFORMANCES",
     "ATTIVA PRIMA LE INFO PRESTAZIONI",
     "ACTIVA ANTES EL PANEL RENDIMIENTO"},
    // LockedBy
    {"LOCKED BY %s", "FIXE PAR %s", "BLOCCATO DA %s", "FIJADO POR %s"},
    // PressToApply
    {"PRESS %s TO APPLY", "%s POUR APPLIQUER", "%s PER APPLICARE", "%s PARA APLICAR"},
    // PressAgainToQuit
    {"PRESS %s AGAIN TO QUIT", "ENCORE %s POUR QUITTER", "ANCORA %s PER USCIRE",
     "%s OTRA VEZ PARA SALIR"},
    // TagNotApplied
    {"NOT APPLIED", "NON APPLIQUE", "NON APPLICATA", "SIN APLICAR"},
    // TagNextLaunch
    {"NEXT LAUNCH", "AU REDEMARRAGE", "AL RIAVVIO", "AL REINICIAR"},
    // TagLocked
    {"LOCKED", "FIXE", "BLOCCATO", "FIJADO"},
    // Window
    {"WINDOW", "FENETRE", "FINESTRA", "VENTANA"},
    // Borderless
    {"BORDERLESS", "SANS BORDURE", "SENZA BORDI", "SIN BORDES"},
    // Fullscreen
    {"FULLSCREEN", "PLEIN ECRAN", "SCHERMO INTERO", "PANTALLA COMPLETA"},
    // Off
    {"OFF", "NON", "NO", "NO"},
    // On
    {"ON", "OUI", "SI", "SI"},
    // Low
    {"LOW", "FAIBLE", "BASSA", "BAJA"},
    // Medium
    {"MEDIUM", "MOYEN", "MEDIA", "MEDIA"},
    // High
    {"HIGH", "ELEVE", "ALTA", "ALTA"},
    // RtLow
    {"RT LOW", "RT FAIBLE", "RT BASSA", "RT BAJA"},
    // RtMedium
    {"RT MEDIUM", "RT MOYEN", "RT MEDIA", "RT MEDIA"},
    // RtHigh
    {"RT HIGH", "RT ELEVE", "RT ALTA", "RT ALTA"},
    // TopLeft
    {"TOP LEFT", "HAUT GAUCHE", "ALTO SINISTRA", "ARRIBA IZQUIERDA"},
    // TopRight
    {"TOP RIGHT", "HAUT DROITE", "ALTO DESTRA", "ARRIBA DERECHA"},
    // BottomLeft
    {"BOTTOM LEFT", "BAS GAUCHE", "BASSO SINISTRA", "ABAJO IZQUIERDA"},
    // BottomRight
    {"BOTTOM RIGHT", "BAS DROITE", "BASSO DESTRA", "ABAJO DERECHA"},
    // Vertical
    {"VERTICAL", "VERTICAL", "VERTICALE", "VERTICAL"},
    // Horizontal
    {"HORIZONTAL", "HORIZONTAL", "ORIZZONTALE", "HORIZONTAL"},
    // TabDisplay
    {"DISPLAY", "AFFICHAGE", "SCHERMO", "PANTALLA"},
    // TabGraphics
    {"GRAPHICS", "GRAPHISMES", "GRAFICA", "GRAFICOS"},
    // TabGame
    {"GAME", "JEU", "GIOCO", "JUEGO"},
    // KeyEnter
    {"ENTER", "ENTREE", "INVIO", "INTRO"},
    // KeyEsc
    {"ESC", "ECHAP", "ESC", "ESC"},
    // KeyArrows
    {"ARROWS", "FLECHES", "FRECCE", "FLECHAS"},
    // KeyDpad
    {"D-PAD", "CROIX", "CROCE", "CRUCETA"},
    // DoChange
    {"CHANGE", "CHANGER", "CAMBIA", "CAMBIAR"},
    // DoSection
    {"SECTION", "RUBRIQUE", "SEZIONE", "SECCION"},
    // DoApply
    {"APPLY", "APPLIQUER", "APPLICA", "APLICAR"},
    // DoReset
    {"RESET", "DEFAUT", "RIPRISTINA", "RESTABLECER"},
    // DoClose
    {"CLOSE", "FERMER", "CHIUDI", "CERRAR"},
    // DoQuit
    {"QUIT", "QUITTER", "ESCI", "SALIR"},
    // PcSettings
#if defined(__APPLE__) && TARGET_OS_IPHONE
    {"IPAD SETTINGS", "PARAMETRES IPAD", "IMPOSTAZIONI IPAD", "AJUSTES IPAD"},
#elif defined(__APPLE__)
    {"MAC SETTINGS", "PARAMETRES MAC", "IMPOSTAZIONI MAC", "AJUSTES MAC"},
#else
    {"PC SETTINGS", "PARAMETRES PC", "IMPOSTAZIONI PC", "AJUSTES PC"},
#endif
    // Play
    {"PLAY", "JOUER", "GIOCA", "JUGAR"},
    // InstalledPressKey
    {"GAME INSTALLED - PRESS %s TO PLAY",
     "JEU INSTALLE - %s POUR JOUER",
     "GIOCO INSTALLATO - %s PER GIOCARE",
     "JUEGO INSTALADO - %s PARA JUGAR"},
    // InstallTheGame
    {"INSTALL THE GAME", "INSTALLER LE JEU", "INSTALLA IL GIOCO", "INSTALAR EL JUEGO"},
    // InstallHow
    {"DROP YOUR XBLA PACKAGE HERE, OR PRESS %s TO BROWSE",
     "DEPOSEZ LE PAQUET XBLA ICI, OU %s POUR PARCOURIR",
     "TRASCINA QUI IL PACCHETTO XBLA, O %s PER SFOGLIARE",
     "ARRASTRA AQUI EL PAQUETE XBLA, O %s PARA EXAMINAR"},
    // InstallSize
    {"ABOUT 825 MB. NEEDS 2 GB OF FREE SPACE",
     "ENVIRON 825 MO. 2 GO D'ESPACE LIBRE REQUIS",
     "CIRCA 825 MB. SERVONO 2 GB LIBERI",
     "UNOS 825 MB. NECESITA 2 GB LIBRES"},
    // Installing
    {"INSTALLING", "INSTALLATION", "INSTALLAZIONE", "INSTALANDO"},
    // Copying
    {"COPYING - %u OF %u MB",
     "COPIE - %u SUR %u MO",
     "COPIA - %u DI %u MB",
     "COPIANDO - %u DE %u MB"},
    // Unpacking
    {"UNPACKING - %u OF %u MB",
     "EXTRACTION - %u SUR %u MO",
     "ESTRAZIONE - %u DI %u MB",
     "EXTRAYENDO - %u DE %u MB"},
    // NotAPackage
    {"THAT FILE IS NOT AN XBOX 360 PACKAGE",
     "CE FICHIER N'EST PAS UN PAQUET XBOX 360",
     "QUEL FILE NON E UN PACCHETTO XBOX 360",
     "ESE ARCHIVO NO ES UN PAQUETE XBOX 360"},
    // OtherGame
    {"THAT PACKAGE IS NOT DEAD RISING 2: CASE ZERO",
     "CE PAQUET N'EST PAS DEAD RISING 2: CASE ZERO",
     "QUEL PACCHETTO NON E DEAD RISING 2: CASE ZERO",
     "ESE PAQUETE NO ES DEAD RISING 2: CASE ZERO"},
    // NotInFolder
    {"DEAD RISING 2: CASE ZERO IS NOT IN THAT FOLDER",
     "DEAD RISING 2: CASE ZERO N'EST PAS DANS CE DOSSIER",
     "DEAD RISING 2: CASE ZERO NON E IN QUELLA CARTELLA",
     "DEAD RISING 2: CASE ZERO NO ESTA EN ESA CARPETA"},
    // RightPackage
    {"THE RIGHT ONE HAS NO EXTENSION AND IS ABOUT 825 MB",
     "LE BON N'A PAS D'EXTENSION ET FAIT ENVIRON 825 MO",
     "QUELLO GIUSTO E SENZA ESTENSIONE, CIRCA 825 MB",
     "EL CORRECTO NO TIENE EXTENSION Y OCUPA UNOS 825 MB"},
    // CouldNotCopy
    {"COULD NOT COPY THE PACKAGE",
     "COPIE DU PAQUET IMPOSSIBLE",
     "IMPOSSIBILE COPIARE IL PACCHETTO",
     "NO SE PUDO COPIAR EL PAQUETE"},
    // InstallFailed
    {"INSTALL FAILED", "ECHEC DE L'INSTALLATION", "INSTALLAZIONE FALLITA", "FALLO DE INSTALACION"},
    // NoPicker
    {"NO FILE PICKER FOUND",
     "AUCUN SELECTEUR DE FICHIERS",
     "NESSUN SELETTORE DI FILE",
     "NO HAY SELECTOR DE ARCHIVOS"},
    // DropInstead
    {"DROP THE PACKAGE ONTO THIS WINDOW INSTEAD",
     "DEPOSEZ PLUTOT LE PAQUET SUR CETTE FENETRE",
     "TRASCINA IL PACCHETTO SU QUESTA FINESTRA",
     "ARRASTRA EL PAQUETE A ESTA VENTANA"},
};
static_assert(sizeof(kTable) / sizeof(kTable[0]) == size_t(UiStr::Count),
              "every UiStr needs its four strings, in enum order");
} // namespace

int UiTextLanguage()
{
    switch (Settings_Language())
    {
        case 4: return 4;   // French
        case 6: return 6;   // Italian
        case 5: return 5;   // Spanish
        default: return 1;  // English — and Japanese (2) / Korean (7), which the
                            // bitmap font cannot draw
    }
}

const char* UiText(UiStr id)
{
    const size_t i = size_t(id);
    if (i >= size_t(UiStr::Count))
        return "?";
    const Entry& e = kTable[i];
    switch (UiTextLanguage())
    {
        case 4: return e.fr;
        case 6: return e.it;
        case 5: return e.es;
        default: return e.en;
    }
}
