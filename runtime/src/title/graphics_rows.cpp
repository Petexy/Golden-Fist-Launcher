// The rows of the port's settings in OPTIONS (see graphics_rows.h).

#include "title/graphics_rows.h"

#include "title/language.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

namespace cafe::title::graphics {
namespace {

using namespace host::display;
using language::Text;
using menudata::SettingsScreen;

// The title's own words, as its options have them.
constexpr const char *kOn = "#4,523", *kOff = "#4,524", *kDefault = "#4,609", *kDefaultLine = "#4,643";

// In the languages' order: English, French, German, Italian, Spanish, Russian, Polish. The names are the launcher's
// (launcher/i18n), in capitals as the title's options are; a line has room for some 95 letters.
struct Name {
    Row row;
    Text label, line;
};
constexpr Name kNames[] = {
    {Row::kFullscreen,
     {"FULLSCREEN", "PLEIN ÉCRAN", "VOLLBILD", "SCHERMO INTERO", "PANTALLA COMPLETA", "ПОЛНЫЙ ЭКРАН", "PEŁNY EKRAN"},
     {"Play fullscreen. F11 switches it too.", "Jouer en plein écran. F11 permet aussi d'en changer.",
      "Im Vollbild spielen. F11 schaltet es auch um.", "Gioca a schermo intero. Anche F11 lo cambia.",
      "Juega a pantalla completa. F11 también lo cambia.", "Играть на весь экран. Переключает и клавиша F11.",
      "Graj na pełnym ekranie. Przełącza to też klawisz F11."}},
    {Row::kResolution,
     {"RESOLUTION", "RÉSOLUTION", "AUFLÖSUNG", "RISOLUZIONE", "RESOLUCIÓN", "РАЗРЕШЕНИЕ", "ROZDZIELCZOŚĆ"},
     {"The size the game draws at, scaled to the window or the screen.",
      "La taille à laquelle le jeu dessine, mise à l'échelle de la fenêtre ou de l'écran.",
      "Die Größe, in der das Spiel zeichnet, skaliert auf Fenster oder Bildschirm.",
      "La dimensione a cui il gioco disegna, adattata alla finestra o allo schermo.",
      "El tamaño al que dibuja el juego, escalado a la ventana o a la pantalla.",
      "Размер, в котором рисует игра; масштабируется под окно или экран.",
      "Rozmiar, w jakim gra rysuje, skalowany do okna lub ekranu."}},
    {Row::kPicture,
     {"PICTURE", "IMAGE", "BILD", "IMMAGINE", "IMAGEN", "ИЗОБРАЖЕНИЕ", "OBRAZ"},
     {"On a screen that is not 16:9: fill all of it, or keep black bars.",
      "Sur un écran qui n'est pas en 16:9 : le remplir, ou garder des bandes noires.",
      "Auf einem Bildschirm, der nicht 16:9 ist: ganz füllen oder schwarze Balken behalten.",
      "Su uno schermo che non è 16:9: riempirlo tutto o lasciare le bande nere.",
      "En una pantalla que no es 16:9: llenarla toda o dejar franjas negras.",
      "На экране не 16:9: заполнить его весь или оставить черные полосы.",
      "Na ekranie innym niż 16:9: wypełnić go cały albo zostawić czarne pasy."}},
    {Row::kSelectModels,
     {"3D FIGHTERS ON SELECT", "COMBATTANTS 3D À LA SÉLECTION", "3D-KÄMPFER IN DER AUSWAHL", "LOTTATORI 3D NELLA SELEZIONE",
      "LUCHADORES 3D EN LA SELECCIÓN", "3D-БОЙЦЫ НА ЭКРАНЕ ВЫБОРА", "WOJOWNICY 3D NA EKRANIE WYBORU"},
     {"Picked fighters stand on the select screen as 3D models, with their taunt. Off: pictures only.",
      "Combattants choisis en 3D à l'écran de sélection, avec leur provocation. Sinon : images seules.",
      "Gewählte Kämpfer stehen als 3D-Modelle in der Auswahl und provozieren. Aus: nur die Bilder.",
      "I lottatori scelti appaiono in 3D nella selezione e provocano. Altrimenti solo immagini.",
      "Los luchadores elegidos salen en 3D en la selección, con su provocación. Si no, solo imágenes.",
      "Выбранные бойцы стоят на экране выбора в 3D и дразнят соперника. Выключено: только картинки.",
      "Wybrani wojownicy stoją na ekranie wyboru w 3D i prowokują rywala. Wyłączone: same obrazki."}},
    {Row::kUpscaler,
     {"UPSCALING", "MISE À L'ÉCHELLE", "HOCHSKALIERUNG", "UPSCALING", "REESCALADO", "МАСШТАБИРОВАНИЕ", "SKALOWANIE"},
     {"The game draws at Resolution's size, and a large, sharp picture is made of it.",
      "Le jeu dessine à la taille de la résolution, et une grande image nette en est tirée.",
      "Das Spiel zeichnet in der Auflösung, und daraus entsteht ein großes, scharfes Bild.",
      "Il gioco disegna alla sua risoluzione, e se ne ricava un'immagine grande e nitida.",
      "El juego dibuja a su resolución, y con ello se crea una imagen grande y nítida.",
      "Игра рисует в своем разрешении, а из этого делается большое четкое изображение.",
      "Gra rysuje w swojej rozdzielczości, a z tego powstaje duży, ostry obraz."}},
    {Row::kUpscaleTo,
     {"UPSCALE TO", "MISE À L'ÉCHELLE VERS", "ZIELGRÖSSE", "UPSCALING FINO A", "REESCALAR A", "МАСШТАБИРОВАТЬ ДО", "SKALUJ DO"},
     {"The size of the picture that upscaling makes.", "La taille de l'image que crée la mise à l'échelle.",
      "Die Größe des Bildes, das die Hochskalierung erzeugt.", "La dimensione dell'immagine creata dall'upscaling.",
      "El tamaño de la imagen que crea el reescalado.", "Размер изображения, которое создает масштабирование.",
      "Rozmiar obrazu, który tworzy skalowanie."}},
    {Row::kSharpness,
     {"SHARPENING", "NETTETÉ", "SCHÄRFEN", "NITIDEZZA", "NITIDEZ", "РЕЗКОСТЬ", "WYOSTRZANIE"},
     {"How much FSR sharpens its picture. More also makes edges harder.",
      "À quel point FSR accentue la netteté. Plus durcit aussi les contours.",
      "Wie stark FSR sein Bild schärft. Mehr macht auch Kanten härter.",
      "Quanto FSR rende nitida l'immagine. Di più rende anche i bordi più duri.",
      "Cuánta nitidez da FSR a su imagen. Más también endurece los bordes.",
      "Насколько FSR повышает резкость. При большей и края становятся жестче.",
      "Jak mocno FSR wyostrza obraz. Więcej utwardza też krawędzie."}},
    {Row::kFrameRate,
     {"FRAME RATE", "IMAGES PAR SECONDE", "BILDRATE", "FOTOGRAMMI AL SECONDO", "FOTOGRAMAS POR SEGUNDO", "ЧАСТОТА КАДРОВ", "LICZBA KLATEK"},
     {"Pictures shown each second. Above 60, extra frames make motion smoother.",
      "Images affichées chaque seconde. Au-delà de 60, des images en plus fluidifient les mouvements.",
      "Bilder pro Sekunde. Über 60 machen Zwischenbilder die Bewegung flüssiger.",
      "Immagini mostrate al secondo. Oltre 60, i fotogrammi extra rendono i movimenti più fluidi.",
      "Imágenes por segundo. Por encima de 60, los fotogramas extra suavizan el movimiento.",
      "Кадров в секунду. Выше 60 дополнительные кадры делают движение плавнее.",
      "Obrazy na sekundę. Powyżej 60 dodatkowe klatki wygładzają ruch."}},
    {Row::kExtraFrames,
     {"EXTRA FRAMES", "IMAGES EN PLUS", "ZWISCHENBILDER", "FOTOGRAMMI EXTRA", "FOTOGRAMAS EXTRA", "ДОП. КАДРЫ", "DODATKOWE KLATKI"},
     {"How the frames between the game's own 60 are made.",
      "Comment sont faites les images entre les 60 du jeu lui-même.",
      "Wie die Bilder zwischen den 60 eigenen des Spiels entstehen.",
      "Come vengono creati i fotogrammi tra i 60 del gioco stesso.",
      "Cómo se hacen los fotogramas entre los 60 del propio juego.",
      "Как получаются кадры между собственными 60 кадрами игры.", "Jak powstają klatki między 60 własnymi klatkami gry."}},
    {Row::kRayTracing,
     {"RAY TRACING", "RAY TRACING", "RAY TRACING", "RAY TRACING", "TRAZADO DE RAYOS", "ТРАССИРОВКА ЛУЧЕЙ", "RAY TRACING"},
     {"Fights lit by rays from each stage's lamps, fires and sky, with real shadows.",
      "Combats éclairés par les lampes, les feux et le ciel de chaque décor, avec de vraies ombres.",
      "Kämpfe im Licht der Lampen, Feuer und des Himmels jeder Stage, mit echten Schatten.",
      "Combattimenti illuminati da lampade, fuochi e cielo di ogni scenario, con ombre vere.",
      "Combates iluminados por las lámparas, los fuegos y el cielo de cada escenario, con sombras reales.",
      "Бои освещают лучи от ламп, огня и неба каждой арены, с настоящими тенями.",
      "Walki w świetle lamp, ognia i nieba każdej areny, z prawdziwymi cieniami."}},
    {Row::kNeuralRendering,
     {"NEURAL RENDERING (DLSS 5)"},
     {"Reworks the picture of the fight for more natural light and depth.",
      "Retravaille l'image du combat pour une lumière et une profondeur plus naturelles.",
      "Überarbeitet das Bild des Kampfes für natürlicheres Licht und mehr Tiefe.",
      "Rielabora l'immagine del combattimento per luce e profondità più naturali.",
      "Rehace la imagen del combate con luz y profundidad más naturales.",
      "Перерабатывает картинку боя, делая свет и глубину естественнее.",
      "Przerabia obraz walki, dając naturalniejsze światło i głębię."}},
    {Row::kFighterDetail,
     {"ADDED FIGHTERS' DETAIL", "DÉTAIL DES COMBATTANTS AJOUTÉS", "DETAIL HINZUGEFÜGTER KÄMPFER", "DETTAGLIO DEI LOTTATORI AGGIUNTI",
      "DETALLE DE LOS LUCHADORES AÑADIDOS", "ДЕТАЛИЗАЦИЯ ДОБАВЛЕННЫХ БОЙЦОВ", "SZCZEGÓŁY DODANYCH WOJOWNIKÓW"},
     {"Reduced: lighter, for slower graphics cards. Improved: sharper, takes more graphics memory.",
      "Réduit : plus légers, pour cartes lentes. Amélioré : plus nets, plus de mémoire graphique.",
      "Reduziert: leichter, für langsame Grafikkarten. Verbessert: schärfer, mehr Grafikspeicher.",
      "Ridotto: più leggeri, per schede lente. Migliorato: più nitidi, più memoria grafica.",
      "Reducido: más ligeros, para tarjetas lentas. Mejorado: más nítidos, más memoria gráfica.",
      "Сниженная: легче, для медленных видеокарт. Улучшенная: четче, нужно больше видеопамяти.",
      "Zmniejszone: lżejsze, dla wolniejszych kart. Ulepszone: ostrzejsze, więcej pamięci karty."}},
    {Row::kDeepSnow,
     {"DEEP SNOW", "NEIGE PROFONDE", "TIEFER SCHNEE", "NEVE ALTA", "NIEVE PROFUNDA", "ГЛУБОКИЙ СНЕГ", "GŁĘBOKI ŚNIEG"},
     {"Snow on Arctic Dream that the fighters push through. Off: flat, as on the Wii U.",
      "Sur Arctic Dream, une neige où les combattants s'enfoncent. Sinon : plate, comme sur Wii U.",
      "Schnee auf Arctic Dream, durch den die Kämpfer pflügen. Aus: flach, wie auf der Wii U.",
      "Su Arctic Dream, neve in cui i lottatori affondano. Altrimenti piatta, come su Wii U.",
      "En Arctic Dream, nieve en la que se hunden los luchadores. Si no, plana, como en Wii U.",
      "Снег на Arctic Dream, который продавливают бойцы. Выключено: плоский, как на Wii U.",
      "Śnieg na Arctic Dream, w którym wojownicy się zapadają. Wyłączony: płaski, jak na Wii U."}},
};
constexpr Text kGraphics{"GRAPHICS", "GRAPHISMES", "GRAFIK", "GRAFICA", "GRÁFICOS", "ГРАФИКА", "GRAFIKA"};
constexpr Text kGraphicsLine{"Adjust graphics settings.", "Régler les paramètres graphiques.", "Grafik-Einstellungen anpassen.",
                             "Modifica le impostazioni grafiche.", "Configura las opciones gráficas.", "Задать настройки графики.",
                             "Dostosuj ustawienia grafiki."};

constexpr Text kAutomatic{"AUTOMATIC", "AUTOMATIQUE", "AUTOMATISCH", "AUTOMATICA", "AUTOMÁTICO", "АВТО", "AUTOMATYCZNIE"};
constexpr Text kFill{"FILL THE SCREEN", "REMPLIR L'ÉCRAN", "BILDSCHIRM FÜLLEN", "RIEMPI LO SCHERMO", "LLENAR LA PANTALLA",
                     "ЗАПОЛНИТЬ ЭКРАН", "WYPEŁNIJ EKRAN"};
constexpr Text kBilinear{"BILINEAR", "BILINÉAIRE", "BILINEAR", "BILINEARE", "BILINEAL", "БИЛИНЕЙНОЕ", "DWULINIOWE"};
constexpr Text kRate{"FPS", "I/S", "FPS", "FPS", "FPS", "FPS", "FPS"};
constexpr Text kDrawn{"DRAWN", "DESSINÉES", "GEZEICHNET", "DISEGNATI", "DIBUJADOS", "РИСУЮТСЯ", "RYSOWANE"};
constexpr Text kGenerated{"GENERATED", "GÉNÉRÉES", "ERZEUGT", "GENERATI", "GENERADOS", "СОЗДАЮТСЯ", "GENEROWANE"};
constexpr Text kLow{"LOW", "FAIBLE", "NIEDRIG", "BASSO", "BAJO", "НИЗКАЯ", "NISKI"};
constexpr Text kHigh{"HIGH", "ÉLEVÉ", "HOCH", "ALTO", "ALTO", "ВЫСОКАЯ", "WYSOKI"};
constexpr Text kReduced{"REDUCED", "RÉDUIT", "REDUZIERT", "RIDOTTO", "REDUCIDO", "СНИЖЕННАЯ", "ZMNIEJSZONE"};
constexpr Text kStandard{"STANDARD", "STANDARD", "STANDARD", "STANDARD", "ESTÁNDAR", "СТАНДАРТНАЯ", "STANDARDOWE"};
constexpr Text kImproved{"IMPROVED", "AMÉLIORÉ", "VERBESSERT", "MIGLIORATO", "MEJORADO", "УЛУЧШЕННАЯ", "ULEPSZONE"};

// Why a row is locked, and what else there is to say in place of its line. {}: what a text is about.
constexpr Text kUpscalingOff{"Upscaling is off.", "La mise à l'échelle est désactivée.", "Hochskalierung ist aus.",
                             "L'upscaling è disattivo.", "El reescalado está desactivado.", "Масштабирование выключено.",
                             "Skalowanie jest wyłączone."};
constexpr Text kFsrOnly{"Only FSR has this setting.", "Seul FSR a ce réglage.", "Nur FSR hat diese Einstellung.",
                        "Solo FSR ha questa impostazione.", "Solo FSR tiene este ajuste.", "Эта настройка есть только у FSR.",
                        "Tylko FSR ma to ustawienie."};
constexpr Text kNoExtraFrames{"At 60 FPS there are no extra frames.", "À 60 i/s, il n'y a pas d'images en plus.",
                              "Bei 60 FPS gibt es keine Zwischenbilder.", "A 60 FPS non ci sono fotogrammi extra.",
                              "A 60 FPS no hay fotogramas extra.", "При 60 FPS дополнительных кадров нет.",
                              "Przy 60 FPS nie ma dodatkowych klatek."};
constexpr Text kFsr4Card{"FSR 4 needs an AMD Radeon RX 9000, 7000 or 6000 series card: FSR 3 runs in its place.",
                         "FSR 4 exige une carte AMD Radeon de la série RX 9000, 7000 ou 6000 : FSR 3 le remplace.",
                         "FSR 4 braucht eine AMD Radeon der Serie RX 9000, 7000 oder 6000: Stattdessen läuft FSR 3.",
                         "FSR 4 richiede una scheda AMD Radeon serie RX 9000, 7000 o 6000: al suo posto c'è FSR 3.",
                         "FSR 4 necesita una tarjeta AMD Radeon serie RX 9000, 7000 o 6000: funciona FSR 3.",
                         "Для FSR 4 нужна видеокарта AMD Radeon RX 9000, 7000 или 6000: вместо него работает FSR 3.",
                         "FSR 4 wymaga karty AMD Radeon z serii RX 9000, 7000 lub 6000: zamiast niego działa FSR 3."};
constexpr Text kFsr4Driver{"The graphics card or its driver lacks what FSR 4 needs: FSR 3 runs in its place.",
                           "Il manque à la carte graphique ou à son pilote ce qu'exige FSR 4 : FSR 3 le remplace.",
                           "Der Grafikkarte oder dem Treiber fehlt etwas, das FSR 4 braucht: Stattdessen läuft FSR 3.",
                           "Alla scheda grafica o al driver manca ciò che serve a FSR 4: al suo posto c'è FSR 3.",
                           "A la tarjeta gráfica o a su controlador le falta lo que FSR 4 necesita: funciona FSR 3.",
                           "Видеокарте или драйверу не хватает того, что нужно FSR 4: вместо него работает FSR 3.",
                           "Karcie graficznej lub sterownikowi brakuje tego, czego wymaga FSR 4: działa FSR 3."};
constexpr Text kFsr4Missing{"FSR 4 is not downloaded yet: get it in the launcher. Until then FSR 3 runs.",
                            "FSR 4 n'est pas encore téléchargé : obtenez-le dans le lanceur. D'ici là, FSR 3 le remplace.",
                            "FSR 4 ist noch nicht heruntergeladen: Hole es im Launcher. Bis dahin läuft FSR 3.",
                            "FSR 4 non è ancora scaricato: ottienilo nel launcher. Fino ad allora c'è FSR 3.",
                            "FSR 4 aún no se ha descargado: obtenlo en el launcher. Hasta entonces funciona FSR 3.",
                            "FSR 4 еще не загружен: получите его в лаунчере. До тех пор работает FSR 3.",
                            "FSR 4 nie jest jeszcze pobrany: pobierz go w launcherze. Do tego czasu działa FSR 3."};
constexpr Text kFsr4Choose{"FSR 4 is not downloaded yet: choose it again to get it. Until then FSR 3 runs.",
                           "FSR 4 n'est pas encore téléchargé : choisissez-le à nouveau pour l'obtenir. D'ici là, FSR 3.",
                           "FSR 4 ist noch nicht heruntergeladen: Wähle es erneut, um es zu holen. Bis dahin läuft FSR 3.",
                           "FSR 4 non è ancora scaricato: sceglilo di nuovo per ottenerlo. Fino ad allora c'è FSR 3.",
                           "FSR 4 aún no se ha descargado: elígelo de nuevo para obtenerlo. Hasta entonces, FSR 3.",
                           "FSR 4 еще не загружен: выберите его снова, чтобы получить. До тех пор работает FSR 3.",
                           "FSR 4 nie jest jeszcze pobrany: wybierz go ponownie, aby go pobrać. Do tego czasu FSR 3."};
constexpr Text kFsr4Update{"FSR 4 is not on this PC yet: Update in the launcher gets it. Until then FSR 3 runs.",
                           "FSR 4 n'est pas encore sur ce PC : la mise à jour dans le lanceur l'obtient. D'ici là, FSR 3.",
                           "FSR 4 ist noch nicht auf diesem PC: Das Update im Launcher holt es. Bis dahin läuft FSR 3.",
                           "FSR 4 non è ancora su questo PC: lo scarica l'aggiornamento nel launcher. Per ora c'è FSR 3.",
                           "FSR 4 aún no está en este PC: lo obtiene \"Actualizar\" en el launcher. Mientras, FSR 3.",
                           "FSR 4 на этом ПК пока нет: его получит обновление в лаунчере. До тех пор работает FSR 3.",
                           "FSR 4 nie ma jeszcze na tym komputerze: pobierze go aktualizacja w launcherze. Na razie FSR 3."};
constexpr Text kFsr4Download{"FSR 4 is being downloaded: {}%. FSR 3 runs until it is ready.",
                             "Téléchargement de FSR 4 : {} %. FSR 3 le remplace en attendant.",
                             "FSR 4 wird heruntergeladen: {} %. Bis es bereit ist, läuft FSR 3.",
                             "Download di FSR 4: {}%. Finché non è pronto c'è FSR 3.",
                             "Descargando FSR 4: {} %. Hasta que esté listo funciona FSR 3.",
                             "FSR 4 загружается: {} %. Пока он не готов, работает FSR 3.",
                             "Pobieranie FSR 4: {}%. Dopóki nie jest gotowy, działa FSR 3."};
constexpr Text kFsr4Build{"FSR 4 is being built for this PC: {}%. FSR 3 runs until it is ready.",
                          "Compilation de FSR 4 pour ce PC : {} %. FSR 3 le remplace en attendant.",
                          "FSR 4 wird für diesen PC gebaut: {} %. Bis es bereit ist, läuft FSR 3.",
                          "Compilazione di FSR 4 per questo PC: {}%. Finché non è pronto c'è FSR 3.",
                          "Compilando FSR 4 para este PC: {} %. Hasta que esté listo funciona FSR 3.",
                          "FSR 4 собирается для этого ПК: {} %. Пока он не готов, работает FSR 3.",
                          "Budowanie FSR 4 dla tego komputera: {}%. Dopóki nie jest gotowy, działa FSR 3."};
constexpr Text kFsr4Tools{"This PC lacks programs to build FSR 4: Get FSR 4 in the launcher names them. FSR 3 runs.",
                          "Il manque des programmes pour compiler FSR 4 : \"Obtenir FSR 4\" du lanceur les nomme.",
                          "Zum Bauen von FSR 4 fehlen Programme: \"FSR 4 holen\" im Launcher nennt sie. FSR 3 läuft.",
                          "Mancano programmi per compilare FSR 4: \"Ottieni FSR 4\" nel launcher dice quali. C'è FSR 3.",
                          "Faltan programas para compilar FSR 4: \"Obtener FSR 4\" del launcher dice cuáles. Va FSR 3.",
                          "Для сборки FSR 4 не хватает программ: их назовет \"Получить FSR 4\" в лаунчере.",
                          "Brakuje programów do zbudowania FSR 4: wymieni je \"Pobierz FSR 4\" w launcherze."};
constexpr Text kFsr4Internet{"FSR 4 could not be downloaded: check the internet connection, then choose it again.",
                             "Échec du téléchargement de FSR 4 : vérifiez la connexion à Internet et choisissez-le à nouveau.",
                             "FSR 4 konnte nicht heruntergeladen werden: Prüfe die Internetverbindung und wähle es erneut.",
                             "Download di FSR 4 non riuscito: controlla la connessione a Internet e sceglilo di nuovo.",
                             "No se pudo descargar FSR 4: comprueba la conexión a Internet y elígelo de nuevo.",
                             "Не удалось загрузить FSR 4: проверьте подключение к интернету и выберите его снова.",
                             "Nie udało się pobrać FSR 4: sprawdź połączenie z internetem i wybierz go ponownie."};
constexpr Text kFsr4Failed{"FSR 4 could not be made ready: Get FSR 4 in the launcher says why. FSR 3 runs.",
                           "FSR 4 n'a pas pu être préparé : \"Obtenir FSR 4\" du lanceur dit pourquoi. FSR 3 le remplace.",
                           "FSR 4 konnte nicht bereitgestellt werden: \"FSR 4 holen\" im Launcher sagt, warum.",
                           "Impossibile preparare FSR 4: \"Ottieni FSR 4\" nel launcher dice perché. C'è FSR 3.",
                           "No se pudo preparar FSR 4: \"Obtener FSR 4\" del launcher dice por qué. Funciona FSR 3.",
                           "Не удалось подготовить FSR 4: причину покажет \"Получить FSR 4\" в лаунчере.",
                           "Nie udało się przygotować FSR 4: \"Pobierz FSR 4\" w launcherze powie, dlaczego. Działa FSR 3."};
constexpr Text kFsr4Broken{"FSR 4's files do not work: get them again in the launcher. Until then FSR 3 runs.",
                           "Fichiers de FSR 4 inutilisables : obtenez-les à nouveau dans le lanceur. FSR 3 le remplace.",
                           "Die Dateien von FSR 4 funktionieren nicht: Hole sie im Launcher neu. Bis dahin läuft FSR 3.",
                           "I file di FSR 4 non funzionano: ottienili di nuovo nel launcher. Fino ad allora c'è FSR 3.",
                           "Los archivos de FSR 4 no funcionan: obtenlos de nuevo en el launcher. Funciona FSR 3.",
                           "Файлы FSR 4 не работают: получите их в лаунчере заново. До тех пор работает FSR 3.",
                           "Pliki FSR 4 nie działają: pobierz je ponownie w launcherze. Do tego czasu działa FSR 3."};
constexpr Text kNoGenerated{"The graphics driver lacks what Generated needs: the extra frames are drawn.",
                            "Il manque au pilote graphique de quoi générer des images : elles sont dessinées.",
                            "Dem Grafiktreiber fehlt etwas, das Erzeugt braucht: Die Zusatzbilder werden gezeichnet.",
                            "Al driver grafico manca ciò che serve a generarli: i fotogrammi extra sono disegnati.",
                            "Al controlador gráfico le falta lo necesario para generarlos: se dibujan.",
                            "Драйверу не хватает нужного для создания кадров: дополнительные кадры рисуются.",
                            "Sterownikowi brakuje tego, czego wymaga generowanie: dodatkowe klatki są rysowane."};
constexpr Text kDisplayAllows{"This display shows {} pictures a second at most.", "Cet écran affiche au plus {} images par seconde.",
                              "Dieser Bildschirm zeigt höchstens {} Bilder pro Sekunde.",
                              "Questo schermo mostra al massimo {} immagini al secondo.",
                              "Esta pantalla muestra como máximo {} imágenes por segundo.",
                              "Этот экран показывает не более {} кадров в секунду.",
                              "Ten ekran pokazuje najwyżej {} obrazów na sekundę."};
constexpr Text kNeuralDrawn{"With Neural Rendering only Generated goes above 60 FPS.",
                            "Avec Neural Rendering, seules les images générées dépassent 60 i/s.",
                            "Mit Neural Rendering geht es nur mit Erzeugt über 60 FPS.",
                            "Con Neural Rendering solo i fotogrammi generati superano i 60 FPS.",
                            "Con Neural Rendering solo los generados pasan de 60 FPS.",
                            "С Neural Rendering выше 60 FPS дают только создаваемые кадры.",
                            "Z Neural Rendering powyżej 60 FPS są tylko klatki generowane."};
constexpr Text kLacks{"Not on this device: the graphics card or its driver lacks {}.",
                      "Impossible sur cet appareil : {} manque à la carte graphique ou à son pilote.",
                      "Auf diesem Gerät nicht möglich: Der Grafikkarte oder dem Treiber fehlt {}.",
                      "Non su questo dispositivo: alla scheda grafica o al suo driver manca {}.",
                      "No en este dispositivo: a la tarjeta gráfica o a su controlador le falta {}.",
                      "Не на этом устройстве: видеокарте или драйверу не хватает {}.",
                      "Nie na tym urządzeniu: karcie graficznej lub sterownikowi brakuje {}."};
constexpr Text kNextStart{"Counts from the next start of the game.", "Prend effet au prochain démarrage du jeu.",
                          "Gilt ab dem nächsten Start des Spiels.", "Ha effetto dal prossimo avvio del gioco.",
                          "Se aplica la próxima vez que se inicie el juego.", "Подействует при следующем запуске игры.",
                          "Zadziała przy następnym uruchomieniu gry."};
constexpr Text kImprovedNext{"From the next start of the game. It takes more graphics memory and disk space.",
                             "Au prochain démarrage du jeu. Demande plus de mémoire graphique et d'espace disque.",
                             "Ab dem nächsten Start des Spiels. Braucht mehr Grafikspeicher und Speicherplatz.",
                             "Dal prossimo avvio del gioco. Richiede più memoria grafica e spazio su disco.",
                             "Desde el próximo inicio del juego. Necesita más memoria gráfica y espacio en disco.",
                             "Со следующего запуска игры. Нужно больше видеопамяти и места на диске.",
                             "Od następnego uruchomienia gry. Wymaga więcej pamięci karty i miejsca na dysku."};
constexpr Text kNeuralCard{"It needs an AMD Radeon RX 9000 series graphics card.",
                           "Il faut une carte graphique AMD Radeon de la série RX 9000.",
                           "Dafür ist eine Grafikkarte der Serie AMD Radeon RX 9000 nötig.",
                           "Serve una scheda grafica AMD Radeon della serie RX 9000.",
                           "Necesita una tarjeta gráfica AMD Radeon de la serie RX 9000.",
                           "Нужна видеокарта серии AMD Radeon RX 9000.", "Potrzebna jest karta graficzna z serii AMD Radeon RX 9000."};
constexpr Text kNeuralDriver{"The graphics driver is too old for it: {} or newer is needed.",
                             "Le pilote graphique est trop ancien : il faut la version {} ou plus récente.",
                             "Der Grafiktreiber ist dafür zu alt: Nötig ist {} oder neuer.",
                             "Il driver grafico è troppo vecchio: serve {} o più recente.",
                             "El controlador gráfico es demasiado antiguo: se necesita {} o posterior.",
                             "Драйвер видеокарты слишком старый: нужен {} или новее.",
                             "Sterownik karty graficznej jest za stary: potrzebny jest {} lub nowszy."};
constexpr Text kNeuralFiles{"Its files are not on this PC yet: the launcher makes them.",
                            "Ses fichiers ne sont pas encore sur ce PC : le lanceur les crée.",
                            "Die Dateien dafür sind noch nicht auf diesem PC: Der Launcher erstellt sie.",
                            "I suoi file non sono ancora su questo PC: li crea il launcher.",
                            "Sus archivos aún no están en este PC: los crea el launcher.",
                            "Его файлов на этом компьютере еще нет: их создает лаунчер.",
                            "Jego plików nie ma jeszcze na tym komputerze: tworzy je launcher."};
constexpr Text kNeuralStopped{"It is off: the game stopped while starting it. Turn it off and on to try again.",
                              "Inactif : le jeu s'est arrêté en le lançant. Désactivez-le et réactivez-le pour réessayer.",
                              "Aus: Das Spiel brach beim Start damit ab. Zum erneuten Versuch aus- und einschalten.",
                              "Non attivo: il gioco si è chiuso avviandolo. Per riprovare, disattivalo e riattivalo.",
                              "Inactivo: el juego se cerró al iniciarlo. Desactívalo y actívalo para reintentarlo.",
                              "Не работает: игра закрылась при запуске с ним. Выключите и включите его для новой попытки.",
                              "Nie działa: gra zamknęła się przy jego starcie. Wyłącz go i włącz, aby spróbować ponownie."};
constexpr Text kNotSaved{"This cannot be saved: it counts until the game closes.",
                         "Impossible de l'enregistrer : cela vaut jusqu'à la fermeture du jeu.",
                         "Das kann nicht gespeichert werden: Es gilt, bis das Spiel beendet wird.",
                         "Impossibile salvarlo: vale fino alla chiusura del gioco.",
                         "No se puede guardar: vale hasta que se cierre el juego.",
                         "Сохранить не удается: действует до закрытия игры.",
                         "Nie można tego zapisać: działa do zamknięcia gry."};
constexpr Text kVariable{"The environment's {} counts in its place."};

std::string say(const Text& text, std::string_view about = {}) {
    std::string s(language::in_current(text));
    if (const size_t at = s.find("{}"); at != std::string::npos) s.replace(at, 2, about);
    return s;
}

const Name& name_of_row(Row row) {
    return *std::find_if(std::begin(kNames), std::end(kNames), [&](const Name& n) { return n.row == row; });
}

template <typename List, typename T> size_t place(const List& list, const T& of) {
    const auto it = std::find(std::begin(list), std::end(list), of);
    return it == std::end(list) ? 0 : static_cast<size_t>(it - std::begin(list));
}

std::string size_name(Resolution r) { return r == Resolution::kAuto ? say(kAutomatic) : std::string(name_of(r)); }

} // namespace

Choices::Choices(const Settings& start) {
#if defined(__ANDROID__)
    const auto usual = {Upscaler::kOff, Upscaler::kGsr1, Upscaler::kGsr2};
#elif defined(__aarch64__)
    const auto usual = {Upscaler::kOff, Upscaler::kGsr1, Upscaler::kGsr2, Upscaler::kFsr3};
#else
    const auto usual = {Upscaler::kOff, Upscaler::kFsr3, Upscaler::kFsr4};
#endif
    for (const Upscaler u : {Upscaler::kOff, Upscaler::kBilinear, Upscaler::kGsr1, Upscaler::kGsr2, Upscaler::kFsr3, Upscaler::kFsr4}) {
        if (std::find(usual.begin(), usual.end(), u) != usual.end() || u == start.upscaler) upscalers.push_back(u);
    }
    sharpness = {0, 25, 50, 75, 100};
    if (std::find(sharpness.begin(), sharpness.end(), start.sharpness) == sharpness.end()) {
        sharpness.insert(std::lower_bound(sharpness.begin(), sharpness.end(), start.sharpness), start.sharpness);
    }
}

std::vector<Row> rows(SettingsScreen screen) {
#if defined(__ANDROID__)
    if (screen == SettingsScreen::kDisplay) return {Row::kResolution, Row::kPicture, Row::kSelectModels};
    return {Row::kUpscaler, Row::kUpscaleTo, Row::kFrameRate, Row::kRayTracing, Row::kFighterDetail, Row::kDeepSnow};
#else
    if (screen == SettingsScreen::kDisplay) return {Row::kFullscreen, Row::kResolution, Row::kPicture, Row::kSelectModels};
    return {Row::kUpscaler,   Row::kUpscaleTo,  Row::kSharpness,       Row::kFrameRate,     Row::kExtraFrames,
#if !defined(__aarch64__)
            Row::kRayTracing, Row::kNeuralRendering,
#endif
            Row::kFighterDetail, Row::kDeepSnow};
#endif
}

std::vector<std::string> values(Row row, const Choices& choices) {
    std::vector<std::string> v;
    switch (row) {
    case Row::kFullscreen:
    case Row::kSelectModels:
    case Row::kNeuralRendering:
    case Row::kDeepSnow: return {kOff, kOn};
    case Row::kResolution:
        for (const Resolution r : kResolutions) v.push_back(size_name(r));
        return v;
    case Row::kPicture: return {say(kFill), "16:9"};
    case Row::kUpscaler:
        for (const Upscaler u : choices.upscalers) {
            v.push_back(u == Upscaler::kOff        ? kOff
                        : u == Upscaler::kFsr3     ? "FSR 3"
                        : u == Upscaler::kFsr4     ? "FSR 4"
                        : u == Upscaler::kBilinear ? say(kBilinear)
                        : u == Upscaler::kGsr2     ? "SNAPDRAGON GSR 2"
                                                   : "SNAPDRAGON GSR 1");
        }
        return v;
    case Row::kUpscaleTo:
        for (const Resolution r : kUpscaleTargets) v.push_back(size_name(r));
        return v;
    case Row::kSharpness:
        for (const uint32_t s : choices.sharpness) v.push_back(s == 0 ? kOff : std::to_string(s) + "%");
        return v;
    case Row::kFrameRate:
        for (const uint32_t fps : kFrameRates) v.push_back(std::to_string(fps) + " " + say(kRate));
        return v;
    case Row::kExtraFrames: return {say(kDrawn), say(kGenerated)};
    case Row::kRayTracing: return {kOff, say(kLow), say(kHigh)};
    case Row::kFighterDetail: return {say(kReduced), say(kStandard), say(kImproved)};
    }
    return v;
}

size_t value_of(Row row, const Choices& choices, const Settings& s) {
    switch (row) {
    case Row::kFullscreen: return s.fullscreen;
    case Row::kResolution: return place(kResolutions, s.resolution);
    case Row::kPicture: return place(kPictures, s.picture);
    case Row::kSelectModels: return s.select_models;
    case Row::kUpscaler: return place(choices.upscalers, s.upscaler);
    case Row::kUpscaleTo: return place(kUpscaleTargets, s.upscale_to);
    case Row::kSharpness: { // (one the launcher has set since: the nearest)
        const auto far = [&](uint32_t v) { return v > s.sharpness ? v - s.sharpness : s.sharpness - v; };
        const auto it = std::min_element(choices.sharpness.begin(), choices.sharpness.end(),
                                         [&](uint32_t a, uint32_t b) { return far(a) < far(b); });
        return static_cast<size_t>(it - choices.sharpness.begin());
    }
    case Row::kFrameRate: return place(kFrameRates, s.frame_rate);
    case Row::kExtraFrames: return place(kExtraFrames, s.extra_frames);
    case Row::kRayTracing: return place(kRayTracings, s.ray_tracing);
    case Row::kNeuralRendering: return s.dlss5;
    case Row::kFighterDetail: return place(kFighterDetails, s.fighter_detail);
    case Row::kDeepSnow: return s.deep_snow;
    }
    return 0;
}

void choose(Row row, const Choices& choices, size_t value, Settings& s) {
    if (value >= values(row, choices).size()) return;
    switch (row) {
    case Row::kFullscreen: s.fullscreen = value != 0; break;
    case Row::kResolution:
        s.resolution = kResolutions[value];
        s.upscale_to = target_for(s.resolution, s.upscale_to);
        break;
    case Row::kPicture: s.picture = kPictures[value]; break;
    case Row::kSelectModels: s.select_models = value != 0; break;
    case Row::kUpscaler: s.upscaler = choices.upscalers[value]; break;
    case Row::kUpscaleTo: s.upscale_to = kUpscaleTargets[value]; break;
    case Row::kSharpness: s.sharpness = choices.sharpness[value]; break;
    case Row::kFrameRate: s.frame_rate = kFrameRates[value]; break;
    case Row::kExtraFrames: s.extra_frames = kExtraFrames[value]; break;
    case Row::kRayTracing: s.ray_tracing = kRayTracings[value]; break;
    case Row::kNeuralRendering: s.dlss5 = value != 0; break;
    case Row::kFighterDetail: s.fighter_detail = kFighterDetails[value]; break;
    case Row::kDeepSnow: s.deep_snow = value != 0; break;
    }
}

bool offered(Row row, const Choices& choices, size_t value, const Settings& s) {
    if (value >= values(row, choices).size()) return false;
    if (row != Row::kUpscaleTo) return true;
    // (A phone makes no larger pictures than its Resolution has, as in the launcher: display_settings.h.)
    if (std::find(std::begin(kResolutions), std::end(kResolutions), kUpscaleTargets[value]) == std::end(kResolutions)) return false;
    return target_for(s.resolution, kUpscaleTargets[value]) == kUpscaleTargets[value];
}

// FSR 4 without its files: what becomes of them.
std::string missing_fsr4(const Facts& f) {
    using Get = host::get_fsr4::State;
    const std::string percent = std::to_string(f.getting.percent / 5 * 5);
    switch (f.getting.step) {
    case Get::Step::kNone: break;
    case Get::Step::kDownload: return say(kFsr4Download, percent);
    case Get::Step::kBuild: return say(kFsr4Build, percent);
    case Get::Step::kReady: return say(kFsr4Build, "100"); // (in use a moment later)
    case Get::Step::kFailed:
        return say(f.getting.why == Get::Why::kTools      ? kFsr4Tools
                   : f.getting.why == Get::Why::kInternet ? kFsr4Internet
                                                          : kFsr4Failed);
    }
    return say(f.gets_fsr4 == Facts::Gets::kHere             ? kFsr4Choose
               : f.gets_fsr4 == Facts::Gets::kLauncherUpdate ? kFsr4Update
                                                             : kFsr4Missing);
}

State state(Row row, const Settings& s, const Facts& f) {
    for (const auto& [of, variable] : f.variables) {
        if (of == row) return {true, say(kVariable, variable)};
    }
    const Upscaler upscaler = f.upscaler.value_or(s.upscaler);
    const uint32_t frame_rate = f.frame_rate.value_or(s.frame_rate);
    // Neural rendering runs, or will: no drawn extra frames then.
    const bool neural = s.dlss5 && f.neural == Facts::Neural::kCan && (f.neural_runs || f.neural_later);
    switch (row) {
    case Row::kUpscaler:
        if (s.upscaler != Upscaler::kFsr4) break;
        switch (f.fsr4) {
        case gpu::Fsr4::kCan: break;
        case gpu::Fsr4::kCard: return {false, say(kFsr4Card)};
        case gpu::Fsr4::kDriver: return {false, say(kFsr4Driver)};
        case gpu::Fsr4::kMissing: return {false, missing_fsr4(f)};
        case gpu::Fsr4::kBroken: return {false, say(kFsr4Broken)};
        }
        break;
    case Row::kUpscaleTo:
        if (upscaler == Upscaler::kOff) return {true, say(kUpscalingOff)};
        break;
    case Row::kSharpness:
        if (upscaler == Upscaler::kOff) return {true, say(kUpscalingOff)};
        if (!is_fsr(upscaler)) return {true, say(kFsrOnly)};
        break;
    case Row::kFrameRate:
        if (s.frame_rate > 60 && f.hz > 0 && fitted_rate(s.frame_rate, f.hz) < s.frame_rate) {
            return {false, say(kDisplayAllows, std::to_string(std::lround(f.hz)))};
        }
        if (s.frame_rate > 60 && neural && s.extra_frames == ExtraFrames::kDrawn) return {false, say(kNeuralDrawn)};
        break;
    case Row::kExtraFrames:
        if (frame_rate <= 60) return {true, say(kNoExtraFrames)};
        if (f.generated_lacks && s.extra_frames == ExtraFrames::kFsr) return {false, say(kNoGenerated)};
        if (neural && s.extra_frames == ExtraFrames::kDrawn) return {false, say(kNeuralDrawn)};
        break;
    case Row::kRayTracing:
        // (On, it can always be turned off.)
        if (!f.rays_lack.empty()) return {s.ray_tracing == RayTracing::kOff, say(kLacks, f.rays_lack)};
        if (!f.rays_now && s.ray_tracing != RayTracing::kOff) return {false, say(kNextStart)};
        break;
    case Row::kNeuralRendering: {
        const bool locked = !s.dlss5;
        switch (f.neural) {
        case Facts::Neural::kCan: break;
        case Facts::Neural::kCard: return {locked, say(kNeuralCard)};
        case Facts::Neural::kDriver: return {locked, say(kNeuralDriver, f.neural_need)};
        case Facts::Neural::kLacks: return {locked, say(kLacks, f.neural_need)};
        case Facts::Neural::kNoFiles: return {locked, say(kNeuralFiles)};
        }
        if (s.dlss5 && !f.neural_runs) return {false, say(f.neural_later ? kNextStart : kNeuralStopped)};
        break;
    }
    case Row::kFighterDetail:
        if ((s.fighter_detail == FighterDetail::kImproved) != f.improved_now)
            return {false, say(f.improved_now ? kNextStart : kImprovedNext)};
        break;
    default: break;
    }
    return {false, say(name_of_row(row).line)};
}

std::string not_saved() { return say(kNotSaved); }

menudata::SettingsMenu menu(const Choices& choices) {
    menudata::SettingsMenu m{say(kGraphics), say(kGraphicsLine), {}, {}};
    const Settings standard;
    for (const SettingsScreen screen : {SettingsScreen::kGraphics, SettingsScreen::kDisplay}) {
        auto& list = screen == SettingsScreen::kGraphics ? m.graphics : m.display;
        for (const Row row : rows(screen)) {
            const Name& name = name_of_row(row);
            list.push_back({say(name.label), say(name.line), values(row, choices), value_of(row, choices, standard)});
        }
    }
    m.graphics.push_back({kDefault, kDefaultLine, {}, 0});
    return m;
}

} // namespace cafe::title::graphics
