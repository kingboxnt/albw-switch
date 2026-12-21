#include "albw_hooks_entry.h"

#include "albw_runtime_hooks.h"
#include "albw_text_patches.h"
#include "albw_texture_cosmetics.h"

#include <array>
#include <string_view>

namespace StarboardTitle {

namespace {

inline constexpr std::array<StarboardCtr::TitleSettingRowSpec, 5> kAlbwSettingsRows{{
    kAlbwDisplayControlSettingRows[0],
    kAlbwDisplayControlSettingRows[1],
    kAlbwDisplayControlSettingRows[2],
    kAlbwCosmeticSettingRows[0],
    kAlbwCosmeticSettingRows[1],
}};

} // namespace

void OnAlbwSettingChanged(std::string_view key, int valueIndex) noexcept {
    OnAlbwRuntimeSettingChanged(key, valueIndex);
    OnAlbwCosmeticSettingChanged(key, valueIndex);
}

namespace {
struct TitleUiPair { std::string_view Key; const char* Value; };
constexpr TitleUiPair kTitleUi_de[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Kameraabstand im Spiel anpassen (setzt sich in Sequenzen zur\xC3\xBC""ck)"},
    {"Aqua Cyan", "Aqua-Cyan"},
    {"Camera distance", "Kameraabstand"},
    {"Cap colour", "M\xC3\xBCtzenfarbe"},
    {"Change Link's cap colour independently from the tunic", "Farbe von Links M\xC3\xBCtze unabh\xC3\xA4ngig vom Gewand \xC3\xA4ndern"},
    {"Change Link's tunic colour (works with native and HD textures)", "Farbe von Links Gewand \xC3\xA4ndern (Original- und HD-Texturen)"},
    {"Choose the colours of Link's tunic and cap", "Farben von Links Gewand und M\xC3\xBCtze w\xC3\xA4hlen"},
    {"Classic Green", "Klassisches Gr\xC3\xBCn"},
    {"Fairy Pink", "Feen-Rosa"},
    {"Far", "Weit"},
    {"Goron Red", "Goronen-Rot"},
    {"Hero White", "Helden-Wei\xC3\x9F"},
    {"Infinite energy", "Unendliche Ausdauer"},
    {"Invincible", "Unverwundbar"},
    {"Keep the energy gauge permanently full", "Ausdauerleiste dauerhaft voll halten"},
    {"Keep your Rupee wallet full at 9,999", "Rubinbeutel dauerhaft bei 9.999 halten"},
    {"L (Boots)", "L (Stiefel)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Herzschlag bei wenig Herzen"},
    {"Max Rupees", "Maximale Rubine"},
    {"Minimap", "Minikarte"},
    {"R (Shield)", "R (Schild)"},
    {"Random", "Zuf\xC3\xA4llig"},
    {"Round minimap in the bottom-left corner during play", "Runde Minikarte unten links w\xC3\xA4hrend des Spiels"},
    {"Royal Purple", "K\xC3\xB6nigliches Lila"},
    {"Shadow", "Schatten"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "Dezenter HD-Vibration-Herzschlag bei kritisch wenig Herzen"},
    {"Sunset Orange", "Sonnenuntergang"},
    {"Take no damage or knockback from enemies and hazards", "Kein Schaden oder R\xC3\xBC""cksto\xC3\x9F durch Gegner und Fallen"},
    {"Triforce Gold", "Triforce-Gold"},
    {"Tunic colour", "Gewandfarbe"},
    {"Very close", "Sehr nah"},
    {"Very far", "Sehr weit"},
    {"ZL (Map Out)", "ZL (Karte -)"},
    {"ZR (Map In)", "ZR (Karte +)"},
    {"Zora Blue", "Zora-Blau"},
};
constexpr TitleUiPair kTitleUi_fr[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Ajuster la distance de la cam\xC3\xA9ra en jeu (r\xC3\xA9initialis\xC3\xA9""e en cin\xC3\xA9matique)"},
    {"Aqua Cyan", "Cyan aqua"},
    {"Camera distance", "Distance cam\xC3\xA9ra"},
    {"Cap colour", "Couleur du bonnet"},
    {"Change Link's cap colour independently from the tunic", "Changer la couleur du bonnet ind\xC3\xA9pendamment de la tunique"},
    {"Change Link's tunic colour (works with native and HD textures)", "Changer la couleur de la tunique (textures d'origine et HD)"},
    {"Choose the colours of Link's tunic and cap", "Choisir les couleurs de la tunique et du bonnet de Link"},
    {"Classic Green", "Vert classique"},
    {"Fairy Pink", "Rose f\xC3\xA9""erique"},
    {"Far", "\xC3\x89loign\xC3\xA9""e"},
    {"Goron Red", "Rouge Goron"},
    {"Hero White", "Blanc h\xC3\xA9ro\xC3\xAFque"},
    {"Infinite energy", "Endurance infinie"},
    {"Invincible", "Invincible"},
    {"Keep the energy gauge permanently full", "Garder la jauge d'endurance toujours pleine"},
    {"Keep your Rupee wallet full at 9,999", "Garder votre bourse pleine \xC3\xA0 9 999 rubis"},
    {"L (Boots)", "L (Bottes)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Battement vie faible"},
    {"Max Rupees", "Rubis au maximum"},
    {"Minimap", "Minicarte"},
    {"R (Shield)", "R (Bouclier)"},
    {"Random", "Al\xC3\xA9""atoire"},
    {"Round minimap in the bottom-left corner during play", "Minicarte ronde en bas \xC3\xA0 gauche pendant la partie"},
    {"Royal Purple", "Violet royal"},
    {"Shadow", "Ombre"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "L\xC3\xA9g\xC3\xA8re vibration HD de battement lorsque la vie est tr\xC3\xA8s basse"},
    {"Sunset Orange", "Orange cr\xC3\xA9puscule"},
    {"Take no damage or knockback from enemies and hazards", "Aucun d\xC3\xA9g\xC3\xA2t ni recul des ennemis et pi\xC3\xA8ges"},
    {"Triforce Gold", "Or Triforce"},
    {"Tunic colour", "Couleur de la tunique"},
    {"Very close", "Tr\xC3\xA8s proche"},
    {"Very far", "Tr\xC3\xA8s \xC3\xA9loign\xC3\xA9""e"},
    {"ZL (Map Out)", "ZL (Carte -)"},
    {"ZR (Map In)", "ZR (Carte +)"},
    {"Zora Blue", "Bleu Zora"},
};
constexpr TitleUiPair kTitleUi_es[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Ajusta la distancia de la c\xC3\xA1mara al jugar (se restablece en escenas)"},
    {"Aqua Cyan", "Cian agua"},
    {"Camera distance", "Distancia c\xC3\xA1mara"},
    {"Cap colour", "Color del gorro"},
    {"Change Link's cap colour independently from the tunic", "Cambia el color del gorro por separado de la t\xC3\xBAnica"},
    {"Change Link's tunic colour (works with native and HD textures)", "Cambia el color de la t\xC3\xBAnica (texturas originales y HD)"},
    {"Choose the colours of Link's tunic and cap", "Elige los colores de la t\xC3\xBAnica y el gorro de Link"},
    {"Classic Green", "Verde cl\xC3\xA1sico"},
    {"Fairy Pink", "Rosa hada"},
    {"Far", "Lejos"},
    {"Goron Red", "Rojo Goron"},
    {"Hero White", "Blanco h\xC3\xA9roe"},
    {"Infinite energy", "Energ\xC3\xAD""a infinita"},
    {"Invincible", "Invencible"},
    {"Keep the energy gauge permanently full", "Mantiene el indicador de energ\xC3\xAD""a siempre lleno"},
    {"Keep your Rupee wallet full at 9,999", "Mantiene la bolsa llena con 9.999 rupias"},
    {"L (Boots)", "L (Botas)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Latido con poca vida"},
    {"Max Rupees", "Rupias al m\xC3\xA1ximo"},
    {"Minimap", "Minimapa"},
    {"R (Shield)", "R (Escudo)"},
    {"Random", "Aleatorio"},
    {"Round minimap in the bottom-left corner during play", "Minimapa redondo en la esquina inferior izquierda al jugar"},
    {"Royal Purple", "Morado real"},
    {"Shadow", "Sombra"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "Suave latido de vibraci\xC3\xB3n HD cuando la salud est\xC3\xA1 muy baja"},
    {"Sunset Orange", "Naranja ocaso"},
    {"Take no damage or knockback from enemies and hazards", "Sin da\xC3\xB1o ni retroceso por enemigos ni trampas"},
    {"Triforce Gold", "Oro Trifuerza"},
    {"Tunic colour", "Color de la t\xC3\xBAnica"},
    {"Very close", "Muy cerca"},
    {"Very far", "Muy lejos"},
    {"ZL (Map Out)", "ZL (Mapa -)"},
    {"ZR (Map In)", "ZR (Mapa +)"},
    {"Zora Blue", "Azul Zora"},
};
constexpr TitleUiPair kTitleUi_it[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Regola la distanza della telecamera in gioco (si ripristina nei filmati)"},
    {"Aqua Cyan", "Ciano acqua"},
    {"Camera distance", "Distanza telecamera"},
    {"Cap colour", "Colore cappello"},
    {"Change Link's cap colour independently from the tunic", "Cambia il colore del cappello separatamente dalla tunica"},
    {"Change Link's tunic colour (works with native and HD textures)", "Cambia il colore della tunica (texture originali e HD)"},
    {"Choose the colours of Link's tunic and cap", "Scegli i colori della tunica e del cappello di Link"},
    {"Classic Green", "Verde classico"},
    {"Fairy Pink", "Rosa fata"},
    {"Far", "Lontano"},
    {"Goron Red", "Rosso Goron"},
    {"Hero White", "Bianco eroe"},
    {"Infinite energy", "Vigore infinito"},
    {"Invincible", "Invincibile"},
    {"Keep the energy gauge permanently full", "Mantiene l'indicatore del vigore sempre pieno"},
    {"Keep your Rupee wallet full at 9,999", "Mantiene il portarupie pieno a 9.999"},
    {"L (Boots)", "L (Stivali)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Battito poca energia"},
    {"Max Rupees", "Rupie massime"},
    {"Minimap", "Minimappa"},
    {"R (Shield)", "R (Scudo)"},
    {"Random", "Casuale"},
    {"Round minimap in the bottom-left corner during play", "Minimappa rotonda in basso a sinistra durante il gioco"},
    {"Royal Purple", "Viola reale"},
    {"Shadow", "Ombra"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "Leggero battito con vibrazione HD quando i cuori sono bassi"},
    {"Sunset Orange", "Arancione tramonto"},
    {"Take no damage or knockback from enemies and hazards", "Nessun danno o contraccolpo da nemici e pericoli"},
    {"Triforce Gold", "Oro Triforza"},
    {"Tunic colour", "Colore tunica"},
    {"Very close", "Molto vicino"},
    {"Very far", "Molto lontano"},
    {"ZL (Map Out)", "ZL (Mappa -)"},
    {"ZR (Map In)", "ZR (Mappa +)"},
    {"Zora Blue", "Blu Zora"},
};
constexpr TitleUiPair kTitleUi_nl[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Pas de camera-afstand aan tijdens het spelen (herstel in tussenfilmpjes)"},
    {"Aqua Cyan", "Aquacyaan"},
    {"Camera distance", "Camera-afstand"},
    {"Cap colour", "Kleur muts"},
    {"Change Link's cap colour independently from the tunic", "Verander de kleur van Links muts los van de tuniek"},
    {"Change Link's tunic colour (works with native and HD textures)", "Verander de kleur van Links tuniek (originele en HD-texturen)"},
    {"Choose the colours of Link's tunic and cap", "Kies de kleuren van Links tuniek en muts"},
    {"Classic Green", "Klassiek groen"},
    {"Fairy Pink", "Fee\xC3\xABnroze"},
    {"Far", "Ver"},
    {"Goron Red", "Goron-rood"},
    {"Hero White", "Heldenwit"},
    {"Infinite energy", "Oneindige energie"},
    {"Invincible", "Onkwetsbaar"},
    {"Keep the energy gauge permanently full", "Houd de energiemeter altijd vol"},
    {"Keep your Rupee wallet full at 9,999", "Houd je portemonnee vol op 9.999 Rupees"},
    {"L (Boots)", "L (Laarzen)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Hartslag bij weinig leven"},
    {"Max Rupees", "Maximale Rupees"},
    {"Minimap", "Minikaart"},
    {"R (Shield)", "R (Schild)"},
    {"Random", "Willekeurig"},
    {"Round minimap in the bottom-left corner during play", "Ronde minikaart linksonder tijdens het spelen"},
    {"Royal Purple", "Koninklijk paars"},
    {"Shadow", "Schaduw"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "Subtiele HD-trilling als hartslag bij kritiek weinig harten"},
    {"Sunset Orange", "Zonsondergang"},
    {"Take no damage or knockback from enemies and hazards", "Geen schade of terugslag van vijanden en gevaren"},
    {"Triforce Gold", "Triforce-goud"},
    {"Tunic colour", "Kleur tuniek"},
    {"Very close", "Heel dichtbij"},
    {"Very far", "Heel ver"},
    {"ZL (Map Out)", "ZL (Kaart -)"},
    {"ZR (Map In)", "ZR (Kaart +)"},
    {"Zora Blue", "Zora-blauw"},
};
constexpr TitleUiPair kTitleUi_pt[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "Ajusta a dist\xC3\xA2ncia da c\xC3\xA2mara no jogo (rep\xC3\xB5""e em cinem\xC3\xA1ticas)"},
    {"Aqua Cyan", "Ciano \xC3\xA1gua"},
    {"Camera distance", "Dist\xC3\xA2ncia da c\xC3\xA2mara"},
    {"Cap colour", "Cor do gorro"},
    {"Change Link's cap colour independently from the tunic", "Muda a cor do gorro de Link separadamente da t\xC3\xBAnica"},
    {"Change Link's tunic colour (works with native and HD textures)", "Muda a cor da t\xC3\xBAnica de Link (texturas originais e HD)"},
    {"Choose the colours of Link's tunic and cap", "Escolhe as cores da t\xC3\xBAnica e do gorro de Link"},
    {"Classic Green", "Verde cl\xC3\xA1ssico"},
    {"Fairy Pink", "Rosa fada"},
    {"Far", "Longe"},
    {"Goron Red", "Vermelho Goron"},
    {"Hero White", "Branco her\xC3\xB3i"},
    {"Infinite energy", "Energia infinita"},
    {"Invincible", "Invenc\xC3\xADvel"},
    {"Keep the energy gauge permanently full", "Mant\xC3\xA9m a barra de energia sempre cheia"},
    {"Keep your Rupee wallet full at 9,999", "Mant\xC3\xA9m a bolsa cheia com 9.999 rupias"},
    {"L (Boots)", "L (Botas)"},
    {"Link", "Link"},
    {"Low-health heartbeat", "Batimento com pouca vida"},
    {"Max Rupees", "Rupias no m\xC3\xA1ximo"},
    {"Minimap", "Minimapa"},
    {"R (Shield)", "R (Escudo)"},
    {"Random", "Aleat\xC3\xB3rio"},
    {"Round minimap in the bottom-left corner during play", "Minimapa redondo no canto inferior esquerdo durante o jogo"},
    {"Royal Purple", "Roxo real"},
    {"Shadow", "Sombra"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "Pulso subtil de vibra\xC3\xA7\xC3\xA3o HD quando a sa\xC3\xBA""de est\xC3\xA1 muito baixa"},
    {"Sunset Orange", "Laranja p\xC3\xB4r do sol"},
    {"Take no damage or knockback from enemies and hazards", "Sem dano nem recuo de inimigos e armadilhas"},
    {"Triforce Gold", "Ouro Triforce"},
    {"Tunic colour", "Cor da t\xC3\xBAnica"},
    {"Very close", "Muito perto"},
    {"Very far", "Muito longe"},
    {"ZL (Map Out)", "ZL (Mapa -)"},
    {"ZR (Map In)", "ZR (Mapa +)"},
    {"Zora Blue", "Azul Zora"},
};
constexpr TitleUiPair kTitleUi_ru[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "\xD0\x94\xD0\xB8\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD\xD1\x86\xD0\xB8\xD1\x8F \xD0\xBA\xD0\xB0\xD0\xBC\xD0\xB5\xD1\x80\xD1\x8B \xD0\xB2\xD0\xBE \xD0\xB2\xD1\x80\xD0\xB5\xD0\xBC\xD1\x8F \xD0\xB8\xD0\xB3\xD1\x80\xD1\x8B (\xD1\x81\xD0\xB1\xD1\x80\xD0\xB0\xD1\x81\xD1\x8B\xD0\xB2\xD0\xB0\xD0\xB5\xD1\x82\xD1\x81\xD1\x8F \xD0\xB2 \xD0\xB7\xD0\xB0\xD1\x81\xD1\x82\xD0\xB0\xD0\xB2\xD0\xBA\xD0\xB0\xD1\x85)"},
    {"Aqua Cyan", "\xD0\x90\xD0\xBA\xD0\xB2\xD0\xB0-\xD1\x86\xD0\xB8\xD0\xB0\xD0\xBD"},
    {"Camera distance", "\xD0\x94\xD0\xB8\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD\xD1\x86\xD0\xB8\xD1\x8F \xD0\xBA\xD0\xB0\xD0\xBC\xD0\xB5\xD1\x80\xD1\x8B"},
    {"Cap colour", "\xD0\xA6\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBA\xD0\xBE\xD0\xBB\xD0\xBF\xD0\xB0\xD0\xBA\xD0\xB0"},
    {"Change Link's cap colour independently from the tunic", "\xD0\x98\xD0\xB7\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB8\xD1\x82\xD1\x8C \xD1\x86\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBA\xD0\xBE\xD0\xBB\xD0\xBF\xD0\xB0\xD0\xBA\xD0\xB0 \xD0\x9B\xD0\xB8\xD0\xBD\xD0\xBA\xD0\xB0 \xD0\xBE\xD1\x82\xD0\xB4\xD0\xB5\xD0\xBB\xD1\x8C\xD0\xBD\xD0\xBE \xD0\xBE\xD1\x82 \xD1\x82\xD1\x83\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB8"},
    {"Change Link's tunic colour (works with native and HD textures)", "\xD0\x98\xD0\xB7\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB8\xD1\x82\xD1\x8C \xD1\x86\xD0\xB2\xD0\xB5\xD1\x82 \xD1\x82\xD1\x83\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB8 \xD0\x9B\xD0\xB8\xD0\xBD\xD0\xBA\xD0\xB0 (\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD\xD0\xB4\xD0\xB0\xD1\x80\xD1\x82\xD0\xBD\xD1\x8B\xD0\xB5 \xD0\xB8 HD-\xD1\x82\xD0\xB5\xD0\xBA\xD1\x81\xD1\x82\xD1\x83\xD1\x80\xD1\x8B)"},
    {"Choose the colours of Link's tunic and cap", "\xD0\x92\xD1\x8B\xD0\xB1\xD0\xB5\xD1\x80\xD0\xB8\xD1\x82\xD0\xB5 \xD1\x86\xD0\xB2\xD0\xB5\xD1\x82\xD0\xB0 \xD1\x82\xD1\x83\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB8 \xD0\xB8 \xD0\xBA\xD0\xBE\xD0\xBB\xD0\xBF\xD0\xB0\xD0\xBA\xD0\xB0 \xD0\x9B\xD0\xB8\xD0\xBD\xD0\xBA\xD0\xB0"},
    {"Classic Green", "\xD0\x9A\xD0\xBB\xD0\xB0\xD1\x81\xD1\x81\xD0\xB8\xD1\x87\xD0\xB5\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9 \xD0\xB7\xD0\xB5\xD0\xBB\xD1\x91\xD0\xBD\xD1\x8B\xD0\xB9"},
    {"Fairy Pink", "\xD0\xA0\xD0\xBE\xD0\xB7\xD0\xBE\xD0\xB2\xD1\x8B\xD0\xB9 \xD1\x84\xD0\xB5\xD0\xB8"},
    {"Far", "\xD0\x94\xD0\xB0\xD0\xBB\xD0\xB5\xD0\xBA\xD0\xBE"},
    {"Goron Red", "\xD0\x9A\xD1\x80\xD0\xB0\xD1\x81\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\x93\xD0\xBE\xD1\x80\xD0\xBE\xD0\xBD"},
    {"Hero White", "\xD0\x91\xD0\xB5\xD0\xBB\xD1\x8B\xD0\xB9 \xD0\xB3\xD0\xB5\xD1\x80\xD0\xBE\xD0\xB9"},
    {"Infinite energy", "\xD0\x91\xD0\xB5\xD1\x81\xD0\xBA\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x87\xD0\xBD\xD0\xB0\xD1\x8F \xD1\x8D\xD0\xBD\xD0\xB5\xD1\x80\xD0\xB3\xD0\xB8\xD1\x8F"},
    {"Invincible", "\xD0\x9D\xD0\xB5\xD1\x83\xD1\x8F\xD0\xB7\xD0\xB2\xD0\xB8\xD0\xBC\xD0\xBE\xD1\x81\xD1\x82\xD1\x8C"},
    {"Keep the energy gauge permanently full", "\xD0\xA8\xD0\xBA\xD0\xB0\xD0\xBB\xD0\xB0 \xD1\x8D\xD0\xBD\xD0\xB5\xD1\x80\xD0\xB3\xD0\xB8\xD0\xB8 \xD0\xB2\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xB7\xD0\xB0\xD0\xBF\xD0\xBE\xD0\xBB\xD0\xBD\xD0\xB5\xD0\xBD\xD0\xB0"},
    {"Keep your Rupee wallet full at 9,999", "\xD0\x9A\xD0\xBE\xD1\x88\xD0\xB5\xD0\xBB\xD1\x91\xD0\xBA \xD0\xB2\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xBF\xD0\xBE\xD0\xBB\xD0\xBE\xD0\xBD (9 999 \xD1\x80\xD1\x83\xD0\xBF\xD0\xB8\xD0\xB9)"},
    {"L (Boots)", "L (\xD0\xA1\xD0\xB0\xD0\xBF\xD0\xBE\xD0\xB3\xD0\xB8)"},
    {"Link", "\xD0\x9B\xD0\xB8\xD0\xBD\xD0\xBA"},
    {"Low-health heartbeat", "\xD0\x9F\xD1\x83\xD0\xBB\xD1\x8C\xD1\x81 \xD0\xBF\xD1\x80\xD0\xB8 \xD0\xBC\xD0\xB0\xD0\xBB\xD0\xBE\xD0\xBC \xD0\xB7\xD0\xB4\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB2\xD1\x8C\xD0\xB5"},
    {"Max Rupees", "\xD0\x9C\xD0\xB0\xD0\xBA\xD1\x81\xD0\xB8\xD0\xBC\xD1\x83\xD0\xBC \xD1\x80\xD1\x83\xD0\xBF\xD0\xB8\xD0\xB9"},
    {"Minimap", "\xD0\x9C\xD0\xB8\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0"},
    {"R (Shield)", "R (\xD0\xA9\xD0\xB8\xD1\x82)"},
    {"Random", "\xD0\xA1\xD0\xBB\xD1\x83\xD1\x87\xD0\xB0\xD0\xB9\xD0\xBD\xD1\x8B\xD0\xB9"},
    {"Round minimap in the bottom-left corner during play", "\xD0\x9A\xD1\x80\xD1\x83\xD0\xB3\xD0\xBB\xD0\xB0\xD1\x8F \xD0\xBC\xD0\xB8\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0 \xD0\xB2 \xD0\xBB\xD0\xB5\xD0\xB2\xD0\xBE\xD0\xBC \xD0\xBD\xD0\xB8\xD0\xB6\xD0\xBD\xD0\xB5\xD0\xBC \xD1\x83\xD0\xB3\xD0\xBB\xD1\x83 \xD0\xB2\xD0\xBE \xD0\xB2\xD1\x80\xD0\xB5\xD0\xBC\xD1\x8F \xD0\xB8\xD0\xB3\xD1\x80\xD1\x8B"},
    {"Royal Purple", "\xD0\x9A\xD0\xBE\xD1\x80\xD0\xBE\xD0\xBB\xD0\xB5\xD0\xB2\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9 \xD1\x84\xD0\xB8\xD0\xBE\xD0\xBB\xD0\xB5\xD1\x82\xD0\xBE\xD0\xB2\xD1\x8B\xD0\xB9"},
    {"Shadow", "\xD0\xA2\xD0\xB5\xD0\xBD\xD1\x8C"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "\xD0\x9B\xD1\x91\xD0\xB3\xD0\xBA\xD0\xB8\xD0\xB9 \xD0\xB8\xD0\xBC\xD0\xBF\xD1\x83\xD0\xBB\xD1\x8C\xD1\x81 HD Rumble \xD0\xBF\xD1\x80\xD0\xB8 \xD0\xBA\xD1\x80\xD0\xB8\xD1\x82\xD0\xB8\xD1\x87\xD0\xB5\xD1\x81\xD0\xBA\xD0\xB8 \xD0\xBD\xD0\xB8\xD0\xB7\xD0\xBA\xD0\xBE\xD0\xBC \xD0\xB7\xD0\xB4\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB2\xD1\x8C\xD0\xB5"},
    {"Sunset Orange", "\xD0\x97\xD0\xB0\xD0\xBA\xD0\xB0\xD1\x82\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\xBE\xD1\x80\xD0\xB0\xD0\xBD\xD0\xB6\xD0\xB5\xD0\xB2\xD1\x8B\xD0\xB9"},
    {"Take no damage or knockback from enemies and hazards", "\xD0\x9D\xD0\xB5\xD1\x82 \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB0 \xD0\xB8 \xD0\xBE\xD1\x82\xD0\xB1\xD1\x80\xD0\xB0\xD1\x81\xD1\x8B\xD0\xB2\xD0\xB0\xD0\xBD\xD0\xB8\xD1\x8F \xD0\xBE\xD1\x82 \xD0\xB2\xD1\x80\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xB2 \xD0\xB8 \xD0\xBB\xD0\xBE\xD0\xB2\xD1\x83\xD1\x88\xD0\xB5\xD0\xBA"},
    {"Triforce Gold", "\xD0\x97\xD0\xBE\xD0\xBB\xD0\xBE\xD1\x82\xD0\xBE \xD0\xA2\xD1\x80\xD0\xB8\xD1\x84\xD0\xBE\xD1\x80\xD1\x81\xD0\xB0"},
    {"Tunic colour", "\xD0\xA6\xD0\xB2\xD0\xB5\xD1\x82 \xD1\x82\xD1\x83\xD0\xBD\xD0\xB8\xD0\xBA\xD0\xB8"},
    {"Very close", "\xD0\x9E\xD1\x87\xD0\xB5\xD0\xBD\xD1\x8C \xD0\xB1\xD0\xBB\xD0\xB8\xD0\xB7\xD0\xBA\xD0\xBE"},
    {"Very far", "\xD0\x9E\xD1\x87\xD0\xB5\xD0\xBD\xD1\x8C \xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB5\xD0\xBA\xD0\xBE"},
    {"ZL (Map Out)", "ZL (\xD0\x9A\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0 -)"},
    {"ZR (Map In)", "ZR (\xD0\x9A\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0 +)"},
    {"Zora Blue", "\xD0\xA1\xD0\xB8\xD0\xBD\xD0\xB8\xD0\xB9 \xD0\x97\xD0\xBE\xD1\x80\xD0\xB0"},
};
constexpr TitleUiPair kTitleUi_ja[] = {
    {"Adjust camera zoom distance during gameplay (auto-resets in cutscenes)", "\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xE4\xB8\xAD\xE3\x81\xAE\xE3\x82\xAB\xE3\x83\xA1\xE3\x83\xA9\xE8\xB7\x9D\xE9\x9B\xA2\xE3\x82\x92\xE8\xAA\xBF\xE6\x95\xB4\xEF\xBC\x88\xE3\x82\xA4\xE3\x83\x99\xE3\x83\xB3\xE3\x83\x88\xE6\x99\x82\xE3\x81\xAF\xE8\x87\xAA\xE5\x8B\x95\xE3\x83\xAA\xE3\x82\xBB\xE3\x83\x83\xE3\x83\x88\xEF\xBC\x89"},
    {"Aqua Cyan", "\xE3\x82\xA2\xE3\x82\xAF\xE3\x82\xA2\xE3\x82\xB7\xE3\x82\xA2\xE3\x83\xB3"},
    {"Camera distance", "\xE3\x82\xAB\xE3\x83\xA1\xE3\x83\xA9\xE8\xB7\x9D\xE9\x9B\xA2"},
    {"Cap colour", "\xE5\xB8\xBD\xE5\xAD\x90\xE3\x81\xAE\xE8\x89\xB2"},
    {"Change Link's cap colour independently from the tunic", "\xE6\x9C\x8D\xE3\x81\xA8\xE3\x81\xAF\xE5\x88\xA5\xE3\x81\xAB\xE3\x83\xAA\xE3\x83\xB3\xE3\x82\xAF\xE3\x81\xAE\xE5\xB8\xBD\xE5\xAD\x90\xE3\x81\xAE\xE8\x89\xB2\xE3\x82\x92\xE5\xA4\x89\xE6\x9B\xB4\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Change Link's tunic colour (works with native and HD textures)", "\xE3\x83\xAA\xE3\x83\xB3\xE3\x82\xAF\xE3\x81\xAE\xE6\x9C\x8D\xE3\x81\xAE\xE8\x89\xB2\xE3\x82\x92\xE5\xA4\x89\xE6\x9B\xB4\xEF\xBC\x88\xE9\x80\x9A\xE5\xB8\xB8\xE3\x83\xBBHD\xE3\x83\x86\xE3\x82\xAF\xE3\x82\xB9\xE3\x83\x81\xE3\x83\xA3\xE5\xAF\xBE\xE5\xBF\x9C\xEF\xBC\x89"},
    {"Choose the colours of Link's tunic and cap", "\xE3\x83\xAA\xE3\x83\xB3\xE3\x82\xAF\xE3\x81\xAE\xE6\x9C\x8D\xE3\x81\xA8\xE5\xB8\xBD\xE5\xAD\x90\xE3\x81\xAE\xE8\x89\xB2\xE3\x82\x92\xE5\xA4\x89\xE6\x9B\xB4\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Classic Green", "\xE3\x82\xAF\xE3\x83\xA9\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF\xE3\x82\xB0\xE3\x83\xAA\xE3\x83\xBC\xE3\x83\xB3"},
    {"Fairy Pink", "\xE3\x83\x95\xE3\x82\xA7\xE3\x82\xA2\xE3\x83\xAA\xE3\x83\xBC\xE3\x83\x94\xE3\x83\xB3\xE3\x82\xAF"},
    {"Far", "\xE9\x81\xA0\xE3\x81\x84"},
    {"Goron Red", "\xE3\x82\xB4\xE3\x83\xAD\xE3\x83\xB3\xE3\x83\xAC\xE3\x83\x83\xE3\x83\x89"},
    {"Hero White", "\xE3\x83\x92\xE3\x83\xBC\xE3\x83\xAD\xE3\x83\xBC\xE3\x83\x9B\xE3\x83\xAF\xE3\x82\xA4\xE3\x83\x88"},
    {"Infinite energy", "\xE3\x81\x8C\xE3\x82\x93\xE3\x81\xB0\xE3\x82\x8A\xE3\x82\xB2\xE3\x83\xBC\xE3\x82\xB8\xE7\x84\xA1\xE9\x99\x90"},
    {"Invincible", "\xE7\x84\xA1\xE6\x95\xB5"},
    {"Keep the energy gauge permanently full", "\xE3\x81\x8C\xE3\x82\x93\xE3\x81\xB0\xE3\x82\x8A\xE3\x82\xB2\xE3\x83\xBC\xE3\x82\xB8\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB\xE6\xBA\x80\xE3\x82\xBF\xE3\x83\xB3\xE3\x81\xAB\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Keep your Rupee wallet full at 9,999", "\xE6\x89\x80\xE6\x8C\x81\xE3\x83\xAB\xE3\x83\x94\xE3\x83\xBC\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB""9,999\xE3\x81\xAB\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"L (Boots)", "L (\xE3\x83\x9A\xE3\x82\xAC\xE3\x82\xB5\xE3\x82\xB9\xE3\x81\xAE\xE9\x9D\xB4)"},
    {"Link", "\xE3\x83\xAA\xE3\x83\xB3\xE3\x82\xAF"},
    {"Low-health heartbeat", "\xE7\x80\x95\xE6\xAD\xBB\xE6\x99\x82\xE3\x81\xAE\xE9\xBC\x93\xE5\x8B\x95\xE6\x8C\xAF\xE5\x8B\x95"},
    {"Max Rupees", "\xE3\x83\xAB\xE3\x83\x94\xE3\x83\xBC\xE6\x9C\x80\xE5\xA4\xA7"},
    {"Minimap", "\xE3\x83\x9F\xE3\x83\x8B\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97"},
    {"R (Shield)", "R (\xE7\x9B\xBE)"},
    {"Random", "\xE3\x83\xA9\xE3\x83\xB3\xE3\x83\x80\xE3\x83\xA0"},
    {"Round minimap in the bottom-left corner during play", "\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xE4\xB8\xAD\xE3\x81\xAB\xE5\xB7\xA6\xE4\xB8\x8B\xE3\x81\xAB\xE4\xB8\xB8\xE3\x81\x84\xE3\x83\x9F\xE3\x83\x8B\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97\xE3\x82\x92\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Royal Purple", "\xE3\x83\xAD\xE3\x82\xA4\xE3\x83\xA4\xE3\x83\xAB\xE3\x83\x91\xE3\x83\xBC\xE3\x83\x97\xE3\x83\xAB"},
    {"Shadow", "\xE3\x82\xB7\xE3\x83\xA3\xE3\x83\x89\xE3\x82\xA6"},
    {"Subtle HD Rumble heartbeat pulse when health is critically low", "\xE3\x83\x8F\xE3\x83\xBC\xE3\x83\x88\xE3\x81\x8C\xE5\xB0\x91\xE3\x81\xAA\xE3\x81\x84\xE6\x99\x82\xE3\x81\xABHD\xE6\x8C\xAF\xE5\x8B\x95\xE3\x81\xA7\xE9\xBC\x93\xE5\x8B\x95\xE3\x82\x92\xE8\xA1\xA8\xE7\x8F\xBE\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Sunset Orange", "\xE3\x82\xB5\xE3\x83\xB3\xE3\x82\xBB\xE3\x83\x83\xE3\x83\x88\xE3\x82\xAA\xE3\x83\xAC\xE3\x83\xB3\xE3\x82\xB8"},
    {"Take no damage or knockback from enemies and hazards", "\xE6\x95\xB5\xE3\x82\x84\xE4\xBB\x95\xE6\x8E\x9B\xE3\x81\x91\xE3\x81\x8B\xE3\x82\x89\xE3\x81\xAE\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x81\xA8\xE3\x83\x8E\xE3\x83\x83\xE3\x82\xAF\xE3\x83\x90\xE3\x83\x83\xE3\x82\xAF\xE3\x82\x92\xE7\x84\xA1\xE5\x8A\xB9\xE5\x8C\x96"},
    {"Triforce Gold", "\xE3\x83\x88\xE3\x83\xA9\xE3\x82\xA4\xE3\x83\x95\xE3\x82\xA9\xE3\x83\xBC\xE3\x82\xB9\xE3\x82\xB4\xE3\x83\xBC\xE3\x83\xAB\xE3\x83\x89"},
    {"Tunic colour", "\xE6\x9C\x8D\xE3\x81\xAE\xE8\x89\xB2"},
    {"Very close", "\xE3\x81\xA8\xE3\x81\xA6\xE3\x82\x82\xE8\xBF\x91\xE3\x81\x84"},
    {"Very far", "\xE3\x81\xA8\xE3\x81\xA6\xE3\x82\x82\xE9\x81\xA0\xE3\x81\x84"},
    {"ZL (Map Out)", "ZL (\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97\xE7\xB8\xAE\xE5\xB0\x8F)"},
    {"ZR (Map In)", "ZR (\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97\xE6\x8B\xA1\xE5\xA4\xA7)"},
    {"Zora Blue", "\xE3\x82\xBE\xE3\x83\xBC\xE3\x83\xA9\xE3\x83\x96\xE3\x83\xAB\xE3\x83\xBC"},
};
template <size_t N>
const char* FindTitleUi(const TitleUiPair (&table)[N], std::string_view key) noexcept {
    for (const TitleUiPair& entry : table) {
        if (entry.Key == key) return entry.Value;
    }
    return nullptr;
}
} // namespace

const char* TranslateAlbwUiText(std::string_view enText, std::string_view langCode) noexcept {
    if (enText.empty() || langCode.empty() || langCode == "en") return nullptr;
    if (langCode == "de") return FindTitleUi(kTitleUi_de, enText);
    if (langCode == "fr") return FindTitleUi(kTitleUi_fr, enText);
    if (langCode == "es") return FindTitleUi(kTitleUi_es, enText);
    if (langCode == "it") return FindTitleUi(kTitleUi_it, enText);
    if (langCode == "nl") return FindTitleUi(kTitleUi_nl, enText);
    if (langCode == "pt") return FindTitleUi(kTitleUi_pt, enText);
    if (langCode == "ru") return FindTitleUi(kTitleUi_ru, enText);
    if (langCode == "ja") return FindTitleUi(kTitleUi_ja, enText);
    return nullptr;
}

StarboardCtr::TitleSettingsProvider MakeAlbwSettingsProvider() noexcept {
    StarboardCtr::TitleSettingsProvider provider{};
    provider.Rows = kAlbwSettingsRows;
    provider.OnSettingChanged = &OnAlbwSettingChanged;
    provider.CategoryStyles = kAlbwSettingCategoryStyles;
    provider.TranslateText = &TranslateAlbwUiText;
    return provider;
}

StarboardCtr::TitleCheatsProvider MakeAlbwCheatsProviderOutOfLine() noexcept {
    return MakeAlbwCheatsProvider();
}

StarboardCtr::TitleNativeOverlayProvider MakeAlbwNativeOverlayProviderOutOfLine() noexcept {
    return MakeAlbwNativeOverlayProvider();
}

StarboardCtr::TextureColorTransformHooks MakeAlbwTextureColorTransformHooksOutOfLine() noexcept {
    return MakeAlbwTextureColorTransformHooks();
}

std::span<const StarboardCtr::TextureHashAlias> AlbwTextureHashAliasesOutOfLine() noexcept {
    return kAlbwTextureHashAliases;
}

bool AlbwPatchMessageTextOutOfLine(std::span<uint8_t> data) noexcept {
    return AlbwPatchMessageText(data);
}

} // namespace StarboardTitle
