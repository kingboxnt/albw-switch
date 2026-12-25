// Out-of-line canvas drawing for ALBW's native single-screen menu, Full Map,
// circular minimap, and Dungeon Keys HUD. Editing UI visuals here recompiles
// only this translation unit instead of sm3dl_native_game.cpp.

#include "albw_native_menu.h"

#include <cstring>

namespace StarboardTitle {

const AlbwChromeLabels& AlbwChromeLabelsForLanguage(std::string_view lang) noexcept {
    static constexpr AlbwChromeLabels kEn{
        "Items", "Gear", "System", "Map", "Menu", "Close", "Cancel",
        "Continue", "Settings", "Return to Title",
        "Rented", "Upgraded", "Bottle", "Equip Y", "Equip X", "Confirm",
        "Fast Travel", "Maiamai", "Skip", "Hyrule", "Lorule", "Fly Here", "Select Weather Vane",
        "Zoom In", "Zoom Out", "Place Pin", "Edit Pin", "Colour", "Delete", "Select Floor",
        "Pieces", "Found", "Held", "Great Spin Learned", "Sage Rescued",
        "Equip your items.", "View your gear.",
    };
    static constexpr AlbwChromeLabels kDe{
        "Items", "Status", "System", "Karte", "Men\xC3\xBC", "Zur\xC3\xBC""ck", "Abbruch",
        "Weiter", "Optionen", "Zum Titelbild",
        "Geliehen", "Upgrade", "Flasche", "Y belegen", "X belegen", "OK",
        "Reisen", "Maimai", "\xC3\x9C""berspringen", "Hyrule", "Lorule", "Hierher", "Wetterhahn w\xC3\xA4hlen",
        "Zoom +", "Zoom -", "Pin setzen", "Pin \xC3\xA4ndern", "Farbe", "L\xC3\xB6schen", "Etage",
        "Teile", "gefunden", "Besitz", "Gro\xC3\x9F""e Wirbelattacke", "Weiser gerettet",
        "Items ausr\xC3\xBCsten.", "Ausr\xC3\xBCstung ansehen.",
    };
    static constexpr AlbwChromeLabels kFr{
        "Objets", "Statut", "Syst\xC3\xA8me", "Carte", "Menu", "Fermer", "Annuler",
        "Continuer", "Options", "Retour au titre",
        "Lou\xC3\xA9", "Am\xC3\xA9lior\xC3\xA9", "Flacon", "\xC3\x89quiper Y", "\xC3\x89quiper X", "Valider",
        "Voyager", "Ti'gorneau", "Passer", "Hyrule", "Lorule", "Voler ici", "Choisir girouette",
        "Zoom +", "Zoom -", "Placer", "Modifier", "Couleur", "Effacer", "\xC3\x89tage",
        "fragments", "trouv\xC3\xA9s", "En poche", "Grande attaque", "Sage sauv\xC3\xA9",
        "\xC3\x89quiper vos objets.", "Voir votre \xC3\xA9quipement.",
    };
    static constexpr AlbwChromeLabels kEs{
        "Objetos", "Equipo", "Sistema", "Mapa", "Men\xC3\xBA", "Cerrar", "Cancelar",
        "Continuar", "Ajustes", "Volver al t\xC3\xADtulo",
        "Alquilado", "Mejorado", "Botella", "Equipar Y", "Equipar X", "Aceptar",
        "Viajar", "Maimai", "Omitir", "Hyrule", "Lorule", "Volar aqu\xC3\xAD", "Elegir veleta",
        "Acercar", "Alejar", "Poner pin", "Editar pin", "Color", "Borrar", "Planta",
        "piezas", "hallados", "Tienes", "Gran ataque", "Sabio rescatado",
        "Equipa tus objetos.", "Ver tu equipo.",
    };
    static constexpr AlbwChromeLabels kIt{
        "Oggetti", "Stato", "Sistema", "Mappa", "Menu", "Chiudi", "Annulla",
        "Continua", "Opzioni", "Torna al titolo",
        "Noleggio", "Potenziato", "Ampolla", "Assegna Y", "Assegna X", "Conferma",
        "Viaggia", "Maimai", "Salta", "Hyrule", "Lorule", "Vola qui", "Scegli segnavento",
        "Zoom +", "Zoom -", "Metti pin", "Modifica", "Colore", "Elimina", "Piano",
        "frammenti", "trovati", "Posseduti", "Grande attacco", "Saggio salvato",
        "Assegna i tuoi oggetti.", "Guarda l'equipaggiamento.",
    };
    static constexpr AlbwChromeLabels kNl{
        "Voorwerpen", "Uitrusting", "Systeem", "Kaart", "Menu", "Sluiten", "Annuleren",
        "Doorgaan", "Instellingen", "Naar titelscherm",
        "Gehuurd", "Verbeterd", "Fles", "Kies Y", "Kies X", "OK",
        "Reizen", "Maiamai", "Overslaan", "Hyrule", "Lorule", "Vlieg hierheen", "Kies windvaan",
        "Zoom +", "Zoom -", "Pin plaatsen", "Pin bewerken", "Kleur", "Wissen", "Verdieping",
        "delen", "gevonden", "In bezit", "Grote wervelaanval", "Wijze gered",
        "Rust voorwerpen uit.", "Bekijk je uitrusting.",
    };
    static constexpr AlbwChromeLabels kPt{
        "Itens", "Equipamento", "Sistema", "Mapa", "Menu", "Fechar", "Cancelar",
        "Continuar", "Defini\xC3\xA7\xC3\xB5""es", "Voltar ao t\xC3\xADtulo",
        "Alugado", "Melhorado", "Frasco", "Equipar Y", "Equipar X", "Confirmar",
        "Viajar", "Maiamai", "Ignorar", "Hyrule", "Lorule", "Voar para c\xC3\xA1", "Escolher catavento",
        "Zoom +", "Zoom -", "Colocar pin", "Editar pin", "Cor", "Apagar", "Andar",
        "pe\xC3\xA7""as", "encontrados", "Em posse", "Grande ataque", "S\xC3\xA1""bio salvo",
        "Equipa os teus itens.", "Ver o teu equipamento.",
    };
    static constexpr AlbwChromeLabels kJa{
        "\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0",
        "\xE8\xA3\x85\xE5\x82\x99",
        "\xE3\x82\xB7\xE3\x82\xB9\xE3\x83\x86\xE3\x83\xA0",
        "\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97",
        "\xE3\x83\xA1\xE3\x83\x8B\xE3\x83\xA5\xE3\x83\xBC",
        "\xE9\x96\x89\xE3\x81\x98\xE3\x82\x8B",
        "\xE3\x82\xAD\xE3\x83\xA3\xE3\x83\xB3\xE3\x82\xBB\xE3\x83\xAB",
        "\xE3\x81\xA4\xE3\x81\xA5\xE3\x81\x91\xE3\x82\x8B",
        "\xE8\xA8\xAD\xE5\xAE\x9A",
        "\xE3\x82\xBF\xE3\x82\xA4\xE3\x83\x88\xE3\x83\xAB\xE3\x81\xB8\xE6\x88\xBB\xE3\x82\x8B",
        "\xE3\x83\xAC\xE3\x83\xB3\xE3\x82\xBF\xE3\x83\xAB",
        "\xE5\xBC\xB7\xE5\x8C\x96\xE6\xB8\x88\xE3\x81\xBF",
        "\xE3\x83\x93\xE3\x83\xB3",
        "Y\xE3\x81\xAB\xE8\xA3\x85\xE5\x82\x99",
        "X\xE3\x81\xAB\xE8\xA3\x85\xE5\x82\x99",
        "\xE6\xB1\xBA\xE5\xAE\x9A",
        "\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xB9\xE3\x83\x88\xE3\x83\x88\xE3\x83\xA9\xE3\x83\x99\xE3\x83\xAB",
        "\xE3\x83\x9E\xE3\x82\xA4\xE3\x83\x9E\xE3\x82\xA4",
        "\xE3\x82\xB9\xE3\x82\xAD\xE3\x83\x83\xE3\x83\x97",
        "\xE3\x83\x8F\xE3\x82\xA4\xE3\x83\xA9\xE3\x83\xAB",
        "\xE3\x83\xAD\xE3\x82\xA6\xE3\x83\xA9\xE3\x83\xAB",
        "\xE3\x81\x93\xE3\x81\x93\xE3\x81\xB8\xE9\xA3\x9B\xE3\x81\xB6",
        "\xE9\xA2\xA8\xE8\xA6\x8B\xE9\xB6\x8F\xE3\x82\x92\xE9\x81\xB8\xE3\x81\xB6",
        "\xE6\x8B\xA1\xE5\xA4\xA7",
        "\xE7\xB8\xAE\xE5\xB0\x8F",
        "\xE3\x83\x94\xE3\x83\xB3\xE3\x82\x92\xE7\xBD\xAE\xE3\x81\x8F",
        "\xE3\x83\x94\xE3\x83\xB3\xE7\xB7\xA8\xE9\x9B\x86",
        "\xE8\x89\xB2",
        "\xE5\x89\x8A\xE9\x99\xA4",
        "\xE9\x9A\x8E\xE3\x82\x92\xE9\x81\xB8\xE3\x81\xB6",
        "\xE3\x81\x8B\xE3\x81\x91\xE3\x82\x89",
        "\xE7\x99\xBA\xE8\xA6\x8B",
        "\xE6\x89\x80\xE6\x8C\x81",
        "\xE5\xA4\xA7\xE5\x9B\x9E\xE8\xBB\xA2\xE6\x96\xAC\xE3\x82\x8A\xE7\xBF\x92\xE5\xBE\x97",
        "\xE8\xB3\xA2\xE8\x80\x85\xE6\x95\x91\xE5\x87\xBA",
        "\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0\xE3\x82\x92\xE8\xA3\x85\xE5\x82\x99\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82",
        "\xE8\xA3\x85\xE5\x82\x99\xE3\x82\x92\xE7\xA2\xBA\xE8\xAA\x8D\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82",
    };
    if (lang == "de") return kDe;
    if (lang == "fr") return kFr;
    if (lang == "es") return kEs;
    if (lang == "it") return kIt;
    if (lang == "nl") return kNl;
    if (lang == "pt") return kPt;
    static constexpr AlbwChromeLabels kRu{
        "\xD0\x9F\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82\xD1\x8B",
        "\xD0\xA1\xD0\xBD\xD0\xB0\xD1\x80\xD1\x8F\xD0\xB6.",
        "\xD0\xA1\xD0\xB8\xD1\x81\xD1\x82\xD0\xB5\xD0\xBC\xD0\xB0",
        "\xD0\x9A\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0",
        "\xD0\x9C\xD0\xB5\xD0\xBD\xD1\x8E",
        "\xD0\x97\xD0\xB0\xD0\xBA\xD1\x80\xD1\x8B\xD1\x82\xD1\x8C",
        "\xD0\x9E\xD1\x82\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB0",
        "\xD0\x9F\xD1\x80\xD0\xBE\xD0\xB4\xD0\xBE\xD0\xBB\xD0\xB6\xD0\xB8\xD1\x82\xD1\x8C",
        "\xD0\x9D\xD0\xB0\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xB9\xD0\xBA\xD0\xB8",
        "\xD0\x9D\xD0\xB0 \xD1\x82\xD0\xB8\xD1\x82\xD1\x83\xD0\xBB\xD1\x8C\xD0\xBD\xD1\x8B\xD0\xB9 \xD1\x8D\xD0\xBA\xD1\x80\xD0\xB0\xD0\xBD",
        "\xD0\x92 \xD0\xB0\xD1\x80\xD0\xB5\xD0\xBD\xD0\xB4\xD0\xB5",
        "\xD0\xA3\xD0\xBB\xD1\x83\xD1\x87\xD1\x88\xD0\xB5\xD0\xBD\xD0\xBE",
        "\xD0\x91\xD1\x83\xD1\x82\xD1\x8B\xD0\xBB\xD0\xBA\xD0\xB0",
        "\xD0\x9D\xD0\xB0 Y",
        "\xD0\x9D\xD0\xB0 X",
        "\xD0\x9F\xD0\xBE\xD0\xB4\xD1\x82\xD0\xB2\xD0\xB5\xD1\x80\xD0\xB4\xD0\xB8\xD1\x82\xD1\x8C",
        "\xD0\x9F\xD0\xB5\xD1\x80\xD0\xB5\xD0\xBB\xD1\x91\xD1\x82",
        "\xD0\x9C\xD0\xB0\xD0\xB9\xD1\x8F\xD0\xBC\xD0\xB0\xD0\xB9",
        "\xD0\x9F\xD1\x80\xD0\xBE\xD0\xBF\xD1\x83\xD1\x81\xD1\x82\xD0\xB8\xD1\x82\xD1\x8C",
        "\xD0\xA5\xD0\xB0\xD0\xB9\xD1\x80\xD1\x83\xD0\xBB",
        "\xD0\x9B\xD0\xBE\xD1\x80\xD1\x83\xD0\xBB",
        "\xD0\x9B\xD0\xB5\xD1\x82\xD0\xB5\xD1\x82\xD1\x8C \xD1\x81\xD1\x8E\xD0\xB4\xD0\xB0",
        "\xD0\x92\xD1\x8B\xD0\xB1\xD1\x80\xD0\xB0\xD1\x82\xD1\x8C \xD1\x84\xD0\xBB\xD1\x8E\xD0\xB3\xD0\xB5\xD1\x80",
        "\xD0\x91\xD0\xBB\xD0\xB8\xD0\xB6\xD0\xB5",
        "\xD0\x94\xD0\xB0\xD0\xBB\xD1\x8C\xD1\x88\xD0\xB5",
        "\xD0\x9F\xD0\xBE\xD1\x81\xD1\x82\xD0\xB0\xD0\xB2\xD0\xB8\xD1\x82\xD1\x8C \xD0\xBF\xD0\xB8\xD0\xBD",
        "\xD0\x98\xD0\xB7\xD0\xBC. \xD0\xBF\xD0\xB8\xD0\xBD",
        "\xD0\xA6\xD0\xB2\xD0\xB5\xD1\x82",
        "\xD0\xA3\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8\xD1\x82\xD1\x8C",
        "\xD0\xAD\xD1\x82\xD0\xB0\xD0\xB6",
        "\xD1\x87\xD0\xB0\xD1\x81\xD1\x82\xD0\xB5\xD0\xB9",
        "\xD0\xBD\xD0\xB0\xD0\xB9\xD0\xB4\xD0\xB5\xD0\xBD\xD0\xBE",
        "\xD0\x95\xD1\x81\xD1\x82\xD1\x8C",
        "\xD0\x92\xD0\xB5\xD0\xBB\xD0\xB8\xD0\xBA\xD0\xB8\xD0\xB9 \xD1\x83\xD0\xB4\xD0\xB0\xD1\x80 \xD0\xB8\xD0\xB7\xD1\x83\xD1\x87\xD0\xB5\xD0\xBD",
        "\xD0\x9C\xD1\x83\xD0\xB4\xD1\x80\xD0\xB5\xD1\x86 \xD1\x81\xD0\xBF\xD0\xB0\xD1\x81\xD1\x91\xD0\xBD",
        "\xD0\x9D\xD0\xB0\xD0\xB7\xD0\xBD\xD0\xB0\xD1\x87\xD1\x8C\xD1\x82\xD0\xB5 \xD0\xBF\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82\xD1\x8B.",
        "\xD0\x9F\xD1\x80\xD0\xBE\xD1\x81\xD0\xBC\xD0\xBE\xD1\x82\xD1\x80 \xD1\x81\xD0\xBD\xD0\xB0\xD1\x80\xD1\x8F\xD0\xB6\xD0\xB5\xD0\xBD\xD0\xB8\xD1\x8F.",
    };
    static constexpr AlbwChromeLabels kKo{
        "\xEC\x95\x84\xEC\x9D\xB4\xED\x85\x9C",
        "\xEC\x9E\xA5\xEB\xB9\x84",
        "\xEC\x8B\x9C\xEC\x8A\xA4\xED\x85\x9C",
        "\xEC\xA7\x80\xEB\x8F\x84",
        "\xEB\xA9\x94\xEB\x89\xB4",
        "\xEB\x8B\xAB\xEA\xB8\xB0",
        "\xEC\xB7\xA8\xEC\x86\x8C",
        "\xEA\xB3\x84\xEC\x86\x8D\xED\x95\x98\xEA\xB8\xB0",
        "\xEC\x84\xA4\xEC\xA0\x95",
        "\xED\x83\x80\xEC\x9D\xB4\xED\x8B\x80\xEB\xA1\x9C \xEB\x8F\x8C\xEC\x95\x84\xEA\xB0\x80\xEA\xB8\xB0",
        "\xEB\x8C\x80\xEC\x97\xAC",
        "\xEA\xB0\x95\xED\x99\x94\xEB\x90\xA8",
        "\xEB\xB9\x88 \xEB\xB3\x91",
        "Y \xEC\x9E\xA5\xEC\xB0\xA9",
        "X \xEC\x9E\xA5\xEC\xB0\xA9",
        "\xED\x99\x95\xEC\x9D\xB8",
        "\xEB\xB9\xA0\xEB\xA5\xB8 \xEC\x9D\xB4\xEB\x8F\x99",
        "\xEB\xA7\x88\xEC\x9D\xB4\xEB\xA7\x88\xEC\x9D\xB4",
        "\xEA\xB1\xB4\xEB\x84\x88\xEB\x9B\xB0\xEA\xB8\xB0",
        "\xED\x95\x98\xEC\x9D\xB4\xEB\x9E\x84",
        "\xEB\xA1\x9C\xEC\x9A\xB0\xEB\x9E\x84",
        "\xEC\x97\xAC\xEA\xB8\xB0\xEB\xA1\x9C \xEB\xB9\x84\xED\x96\x89",
        "\xED\x92\x8D\xED\x96\xA5\xEA\xB3\x84 \xEC\x84\xA0\xED\x83\x9D",
        "\xED\x99\x95\xEB\x8C\x80",
        "\xEC\xB6\x95\xEC\x86\x8C",
        "\xED\x95\x80 \xEB\x86\x93\xEA\xB8\xB0",
        "\xED\x95\x80 \xED\x8E\xB8\xEC\xA7\x91",
        "\xEC\x83\x89\xEC\x83\x81",
        "\xEC\x82\xAD\xEC\xA0\x9C",
        "\xEC\xB8\xB5 \xEC\x84\xA0\xED\x83\x9D",
        "\xEC\xA1\xB0\xEA\xB0\x81",
        "\xEB\xB0\x9C\xEA\xB2\xAC",
        "\xEB\xB3\xB4\xEC\x9C\xA0",
        "\xEB\x8C\x80\xED\x9A\x8C\xEC\xA0\x84\xEB\xB2\xA0\xEA\xB8\xB0 \xEC\x8A\xB5\xEB\x93\x9D",
        "\xED\x98\x84\xEC\x9E\x90 \xEA\xB5\xAC\xEC\xB6\x9C",
        "\xEC\x95\x84\xEC\x9D\xB4\xED\x85\x9C\xEC\x9D\x84 \xEC\x9E\xA5\xEC\xB0\xA9\xED\x95\xA9\xEB\x8B\x88\xEB\x8B\xA4.",
        "\xEC\x9E\xA5\xEB\xB9\x84\xEB\xA5\xBC \xED\x99\x95\xEC\x9D\xB8\xED\x95\xA9\xEB\x8B\x88\xEB\x8B\xA4.",
    };
    static constexpr AlbwChromeLabels kZhHans{
        "\xE9\x81\x93\xE5\x85\xB7",
        "\xE8\xA3\x85\xE5\xA4\x87",
        "\xE7\xB3\xBB\xE7\xBB\x9F",
        "\xE5\x9C\xB0\xE5\x9B\xBE",
        "\xE8\x8F\x9C\xE5\x8D\x95",
        "\xE5\x85\xB3\xE9\x97\xAD",
        "\xE5\x8F\x96\xE6\xB6\x88",
        "\xE7\xBB\xA7\xE7\xBB\xAD",
        "\xE8\xAE\xBE\xE7\xBD\xAE",
        "\xE8\xBF\x94\xE5\x9B\x9E\xE6\xA0\x87\xE9\xA2\x98\xE7\x94\xBB\xE9\x9D\xA2",
        "\xE7\xA7\x9F\xE5\x80\x9F",
        "\xE5\xB7\xB2\xE5\xBC\xBA\xE5\x8C\x96",
        "\xE7\x93\xB6\xE5\xAD\x90",
        "\xE8\xA3\x85\xE5\xA4\x87\xE5\x88\xB0 Y",
        "\xE8\xA3\x85\xE5\xA4\x87\xE5\x88\xB0 X",
        "\xE7\xA1\xAE\xE8\xAE\xA4",
        "\xE5\xBF\xAB\xE9\x80\x9F\xE4\xBC\xA0\xE9\x80\x81",
        "\xE9\xBA\xA6\xE9\xBA\xA6",
        "\xE8\xB7\xB3\xE8\xBF\x87",
        "\xE6\xB5\xB7\xE6\x8B\x89\xE9\xB2\x81",
        "\xE6\xB4\x9B\xE6\x8B\x89\xE9\xB2\x81",
        "\xE9\xA3\x9E\xE5\xBE\x80\xE6\xAD\xA4\xE5\xA4\x84",
        "\xE9\x80\x89\xE6\x8B\xA9\xE9\xA3\x8E\xE5\x90\x91\xE6\xA0\x87",
        "\xE6\x94\xBE\xE5\xA4\xA7",
        "\xE7\xBC\xA9\xE5\xB0\x8F",
        "\xE6\x94\xBE\xE7\xBD\xAE\xE6\xA0\x87\xE8\xAE\xB0",
        "\xE7\xBC\x96\xE8\xBE\x91\xE6\xA0\x87\xE8\xAE\xB0",
        "\xE9\xA2\x9C\xE8\x89\xB2",
        "\xE5\x88\xA0\xE9\x99\xA4",
        "\xE9\x80\x89\xE6\x8B\xA9\xE6\xA5\xBC\xE5\xB1\x82",
        "\xE7\xA2\x8E\xE7\x89\x87",
        "\xE5\xB7\xB2\xE6\x89\xBE\xE5\x88\xB0",
        "\xE6\x8C\x81\xE6\x9C\x89",
        "\xE4\xB9\xA0\xE5\xBE\x97\xE5\xA4\xA7\xE5\x9B\x9E\xE6\x97\x8B\xE6\x96\xA9",
        "\xE8\xB4\xA4\xE8\x80\x85\xE5\xB7\xB2\xE8\x8E\xB7\xE6\x95\x91",
        "\xE8\xA3\x85\xE5\xA4\x87\xE4\xBD\xA0\xE7\x9A\x84\xE9\x81\x93\xE5\x85\xB7\xE3\x80\x82",
        "\xE6\x9F\xA5\xE7\x9C\x8B\xE4\xBD\xA0\xE7\x9A\x84\xE8\xA3\x85\xE5\xA4\x87\xE3\x80\x82",
    };
    static constexpr AlbwChromeLabels kZhHant{
        "\xE9\x81\x93\xE5\x85\xB7",
        "\xE8\xA3\x9D\xE5\x82\x99",
        "\xE7\xB3\xBB\xE7\xB5\xB1",
        "\xE5\x9C\xB0\xE5\x9C\x96",
        "\xE9\x81\xB8\xE5\x96\xAE",
        "\xE9\x97\x9C\xE9\x96\x89",
        "\xE5\x8F\x96\xE6\xB6\x88",
        "\xE7\xB9\xBC\xE7\xBA\x8C",
        "\xE8\xA8\xAD\xE5\xAE\x9A",
        "\xE8\xBF\x94\xE5\x9B\x9E\xE6\xA8\x99\xE9\xA1\x8C\xE7\x95\xAB\xE9\x9D\xA2",
        "\xE7\xA7\x9F\xE5\x80\x9F",
        "\xE5\xB7\xB2\xE5\xBC\xB7\xE5\x8C\x96",
        "\xE7\x93\xB6\xE5\xAD\x90",
        "\xE8\xA3\x9D\xE5\x82\x99\xE8\x87\xB3 Y",
        "\xE8\xA3\x9D\xE5\x82\x99\xE8\x87\xB3 X",
        "\xE7\xA2\xBA\xE8\xAA\x8D",
        "\xE5\xBF\xAB\xE9\x80\x9F\xE5\x82\xB3\xE9\x80\x81",
        "\xE9\xBA\xA5\xE9\xBA\xA5",
        "\xE7\x95\xA5\xE9\x81\x8E",
        "\xE6\xB5\xB7\xE6\x8B\x89\xE9\xAD\xAF",
        "\xE6\xB4\x9B\xE6\x8B\x89\xE9\xAD\xAF",
        "\xE9\xA3\x9B\xE5\xBE\x80\xE6\xAD\xA4\xE8\x99\x95",
        "\xE9\x81\xB8\xE6\x93\x87\xE9\xA2\xA8\xE5\x90\x91\xE6\xA8\x99",
        "\xE6\x94\xBE\xE5\xA4\xA7",
        "\xE7\xB8\xAE\xE5\xB0\x8F",
        "\xE6\x94\xBE\xE7\xBD\xAE\xE6\xA8\x99\xE8\xA8\x98",
        "\xE7\xB7\xA8\xE8\xBC\xAF\xE6\xA8\x99\xE8\xA8\x98",
        "\xE9\xA1\x8F\xE8\x89\xB2",
        "\xE5\x88\xAA\xE9\x99\xA4",
        "\xE9\x81\xB8\xE6\x93\x87\xE6\xA8\x93\xE5\xB1\xA4",
        "\xE7\xA2\x8E\xE7\x89\x87",
        "\xE5\xB7\xB2\xE6\x89\xBE\xE5\x88\xB0",
        "\xE6\x8C\x81\xE6\x9C\x89",
        "\xE7\xBF\x92\xE5\xBE\x97\xE5\xA4\xA7\xE8\xBF\xB4\xE6\x97\x8B\xE6\x96\xAC",
        "\xE8\xB3\xA2\xE8\x80\x85\xE5\xB7\xB2\xE7\x8D\xB2\xE6\x95\x91",
        "\xE8\xA3\x9D\xE5\x82\x99\xE4\xBD\xA0\xE7\x9A\x84\xE9\x81\x93\xE5\x85\xB7\xE3\x80\x82",
        "\xE6\x9F\xA5\xE7\x9C\x8B\xE4\xBD\xA0\xE7\x9A\x84\xE8\xA3\x9D\xE5\x82\x99\xE3\x80\x82",
    };
    if (lang == "ru") return kRu;
    if (lang == "ja") return kJa;
    if (lang == "ko") return kKo;
    if (lang == "zh-Hans") return kZhHans;
    if (lang == "zh-Hant") return kZhHant;
    return kEn;
}

namespace detail {

[[nodiscard]] inline const AlbwChromeLabels& ActiveChromeLabels() noexcept {
    return AlbwChromeLabelsForLanguage(StarboardCtr::TitleActiveLanguageCode());
}

[[nodiscard]] constexpr std::string_view ItemIcon(const AlbwMenuItemSpec& spec, uint8_t value) noexcept {
    return (spec.HasLv2 && value >= 3U) ? spec.UpgradedIcon
                                        : ((spec.HasRental && value == 1U) ? spec.RentedIcon : spec.Icon);
}

[[nodiscard]] inline const AlbwMenuItemSpec* FindItemSpec(uint8_t item) noexcept {
    for (const AlbwMenuItemSpec& spec : kAlbwMenuItems) {
        if (spec.Item == item) {
            return &spec;
        }
    }
    return nullptr;
}

// Nintendo-authentic ALBW palette: rich carved Hyrule wood, Triforce gold trim,
// warm parchment in carved stone bevels, royal crimson Collect board, and deep
// description cards inspired by Gm_MainSystemItemTutorialT / CollectTutorialT.
struct MenuPalette {
    uint32_t Dim = Rgba(6, 10, 8, 138);
    uint32_t Panel = Rgba(64, 40, 20, 255);
    uint32_t PanelInner = Rgba(50, 31, 15, 255);
    uint32_t PanelEdge = Rgba(230, 190, 92, 248);
    uint32_t PanelEdgeSoft = Rgba(212, 172, 82, 130);
    uint32_t PanelShade = Rgba(28, 16, 8, 224);
    uint32_t Wood = Rgba(94, 62, 32, 255);
    uint32_t WoodDark = Rgba(52, 34, 18, 252);
    uint32_t CardBg = Rgba(44, 28, 14, 246);
    uint32_t Stone = Rgba(196, 186, 158, 255);
    uint32_t StoneEdge = Rgba(118, 108, 84, 255);
    uint32_t Parchment = Rgba(202, 180, 126, 255);
    uint32_t ParchmentCell = Rgba(234, 218, 172, 255);
    uint32_t ParchmentSelected = Rgba(248, 236, 196, 255);
    uint32_t GearRed = Rgba(122, 24, 24, 255);
    uint32_t GearSlot = Rgba(74, 14, 16, 236);
    uint32_t GearSlotEmpty = Rgba(58, 12, 14, 192);
    uint32_t GearLine = Rgba(214, 156, 84, 176);
    uint32_t MapEdge = Rgba(226, 156, 62, 255);
    uint32_t BarText = Rgba(64, 38, 12, 255);
    uint32_t Accent = Rgba(255, 218, 72);
    uint32_t AccentEdge = Rgba(62, 34, 10);
    uint32_t Text = Rgba(252, 244, 220);
    uint32_t TextSoft = Rgba(216, 200, 168);
    uint32_t BadgeRented = Rgba(148, 66, 188, 242);
    uint32_t BadgeNice = Rgba(218, 166, 44, 246);
    uint32_t BadgeBottle = Rgba(54, 142, 172, 240);
};

inline void DrawCentredText(StarboardCtr::TitleOverlayCanvas& canvas, StarboardCtr::TitleOverlayFont font,
                            float size, float cx, float y, uint32_t colour, std::string_view text) {
    const auto measured = canvas.MeasureText(font, size, text);
    canvas.Text(font, size, cx - measured.W * 0.5F, y, colour, text);
}

inline void DrawFittedCentredText(StarboardCtr::TitleOverlayCanvas& canvas, StarboardCtr::TitleOverlayFont font,
                                  float maxSize, float minSize, float cx, float cy, float maxWidth,
                                  uint32_t colour, std::string_view text) {
    float size = maxSize;
    auto measured = canvas.MeasureText(font, size, text);
    if (maxWidth > 0.0F && measured.W > maxWidth && measured.W > 0.0F) {
        size = std::max(minSize, maxSize * (maxWidth / measured.W));
        measured = canvas.MeasureText(font, size, text);
    }
    canvas.Text(font, size, cx - measured.W * 0.5F, cy - measured.H * 0.5F, colour, text);
}

inline void DrawFittedLeftText(StarboardCtr::TitleOverlayCanvas& canvas, StarboardCtr::TitleOverlayFont font,
                               float maxSize, float minSize, float x, float cy, float maxWidth,
                               uint32_t colour, std::string_view text) {
    float size = maxSize;
    auto measured = canvas.MeasureText(font, size, text);
    if (maxWidth > 0.0F && measured.W > maxWidth && measured.W > 0.0F) {
        size = std::max(minSize, maxSize * (maxWidth / measured.W));
        measured = canvas.MeasureText(font, size, text);
    }
    canvas.Text(font, size, x, cy - measured.H * 0.5F, colour, text);
}

inline void DrawDecoCorners(StarboardCtr::TitleOverlayCanvas& canvas, const StarboardCtr::TitleOverlayRect& r,
                            float cornerSize, float alpha = 0.85F) {
    const AlbwIconAtlas& atlas = IconAtlas();
    const uint32_t tint = Fade(Rgba(255, 240, 196, 255), alpha);
    if (atlas.DecoCornerLT != 0U) {
        canvas.Image(atlas.DecoCornerLT, {r.X, r.Y, cornerSize, cornerSize}, 0.0F, 0.0F, 1.0F, 1.0F, tint);
        canvas.Image(atlas.DecoCornerLT, {r.X + r.W - cornerSize, r.Y, cornerSize, cornerSize}, 1.0F, 0.0F, 0.0F,
                     1.0F, tint);
    }
    if (atlas.DecoCornerLB != 0U) {
        canvas.Image(atlas.DecoCornerLB, {r.X, r.Y + r.H - cornerSize, cornerSize, cornerSize}, 0.0F, 0.0F, 1.0F,
                     1.0F, tint);
        canvas.Image(atlas.DecoCornerLB, {r.X + r.W - cornerSize, r.Y + r.H - cornerSize, cornerSize, cornerSize},
                     1.0F, 0.0F, 0.0F, 1.0F, tint);
    }
}

inline void DrawWoodFill(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                         const StarboardCtr::TitleOverlayRect& rect, float rounding, float s) {
    canvas.FillRect(rect, palette.Wood, rounding);
    const AlbwIconAtlas& atlas = IconAtlas();
    if (atlas.WoodTex != 0U) {
        const float pad = 2.0F * s;
        canvas.Image(atlas.WoodTex, {rect.X + pad, rect.Y + pad, std::max(1.0F, rect.W - pad * 2.0F),
                                     std::max(1.0F, rect.H - pad * 2.0F)},
                     0.0F, 0.0F, 1.0F, 1.0F, Rgba(210, 175, 130, 68));
    }
}

inline void DrawBrackets(StarboardCtr::TitleOverlayCanvas& canvas, const StarboardCtr::TitleOverlayRect& rect,
                         uint32_t colour, float length, float thickness) {
    const float x0 = rect.X;
    const float y0 = rect.Y;
    const float x1 = rect.X + rect.W;
    const float y1 = rect.Y + rect.H;
    canvas.FillRect({x0, y0, length, thickness}, colour);
    canvas.FillRect({x0, y0, thickness, length}, colour);
    canvas.FillRect({x1 - length, y0, length, thickness}, colour);
    canvas.FillRect({x1 - thickness, y0, thickness, length}, colour);
    canvas.FillRect({x0, y1 - thickness, length, thickness}, colour);
    canvas.FillRect({x0, y1 - length, thickness, length}, colour);
    canvas.FillRect({x1 - length, y1 - thickness, length, thickness}, colour);
    canvas.FillRect({x1 - thickness, y1 - length, thickness, length}, colour);
}

inline void DrawCursor(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                       const StarboardCtr::TitleOverlayRect& cell, float s, double seconds) {
    const float pulse = 0.5F + 0.5F * static_cast<float>(std::sin(seconds * 5.0));
    const float grow = (2.5F + 2.5F * pulse) * s;
    const StarboardCtr::TitleOverlayRect around{cell.X - grow, cell.Y - grow, cell.W + grow * 2.0F,
                                                cell.H + grow * 2.0F};
    const float length = std::min(cell.W, cell.H) * 0.30F;
    const float edge = 2.0F * s;
    DrawBrackets(canvas, {around.X - edge, around.Y - edge, around.W + edge * 2.0F, around.H + edge * 2.0F},
                 palette.AccentEdge, length + edge * 2.0F, 4.5F * s + edge * 2.0F);
    DrawBrackets(canvas, around, palette.Accent, length, 4.5F * s);
}

inline void DrawRupees(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint16_t rupees,
                       float x, float cy, float s) {
    char text[16];
    std::snprintf(text, sizeof(text), "%u", static_cast<unsigned>(rupees));
    const bool icon = DrawIcon(canvas, "CIS_Rupee_00", x + 15.0F * s, cy, 32.0F * s);
    canvas.Text(StarboardCtr::TitleOverlayFont::Title, 24.0F * s, x + (icon ? 35.0F : 0.0F) * s, cy - 14.0F * s,
                palette.Text, text);
}

inline void DrawSlotBox(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette, uint32_t button,
                        uint8_t item, const AlbwGuestSnapshot& snapshot, float x, float y, float size,
                        bool available) {
    canvas.FillRect({x, y, size, size}, Fade(palette.ParchmentCell, available ? 1.0F : 0.38F), size * 0.16F);
    canvas.StrokeRect({x, y, size, size}, available ? palette.PanelEdge : palette.StoneEdge, size * 0.16F,
                      std::max(2.0F, size * 0.032F));
    const AlbwMenuItemSpec* spec = available && item != AlbwInv::kNone ? FindItemSpec(item) : nullptr;
    if (spec != nullptr) {
        const uint8_t value = item < snapshot.Inventory.size() ? snapshot.Inventory[item] : 2U;
        const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, item);
        const float icx = x + size * 0.54F;
        const float icy = y + size * 0.56F;
        const float isz = size * 0.68F;
        if (bottle == nullptr || !DrawIcon(canvas, bottle->Icon, icx, icy, isz)) {
            (void)DrawIcon(canvas, ItemIcon(*spec, value == 0U ? 2U : value), icx, icy, isz);
        }
    }
    canvas.ButtonGlyph(button, x + size * 0.16F, y + size * 0.16F, size * 0.30F, available ? 1.0F : 0.40F);
}

inline void DrawHeaderPill(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const StarboardCtr::TitleOverlayRect& rect, uint32_t button, std::string_view label,
                           float s, std::string_view iconName = {}) {
    canvas.FillRect(rect, palette.WoodDark, rect.H * 0.5F);
    canvas.StrokeRect(rect, palette.PanelEdgeSoft, rect.H * 0.5F, 1.5F * s);
    const float cy = rect.Y + rect.H * 0.5F;
    float tx = rect.X + 18.0F * s;
    canvas.ButtonGlyph(button, tx, cy, 24.0F * s);
    tx += 18.0F * s;
    if (!iconName.empty() && DrawIcon(canvas, iconName, tx + 10.0F * s, cy, 22.0F * s)) {
        tx += 24.0F * s;
    }
    const float maxLabelW = std::max(32.0F * s, (rect.X + rect.W - 12.0F * s) - tx);
    DrawFittedLeftText(canvas, StarboardCtr::TitleOverlayFont::Title, 19.0F * s, 11.5F * s,
                       tx, cy, maxLabelW, palette.Text, label);
}

inline void DrawItemsTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                         const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                         double seconds) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const AlbwMenuState& menu = shared.Menu;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;

    // Left (~63%): Authentic carved-stone & warm parchment 5x4 item grid.
    const float columnWidth = std::round(std::min(378.0F * s, body.W * 0.355F));
    const float gap = 14.0F * s;
    const StarboardCtr::TitleOverlayRect grid{body.X, body.Y, body.W - columnWidth - gap, body.H};
    canvas.FillRect(grid, palette.Stone, 14.0F * s);
    canvas.StrokeRect(grid, palette.StoneEdge, 14.0F * s, 2.5F * s);
    const float inset = 11.0F * s;
    const StarboardCtr::TitleOverlayRect inner{grid.X + inset, grid.Y + inset, grid.W - inset * 2.0F,
                                               grid.H - inset * 2.0F};
    canvas.FillRect(inner, palette.Parchment, 8.0F * s);
    const float line = 3.0F * s;
    const float cellW = (inner.W - line * static_cast<float>(kAlbwMenuColumns + 1)) /
                        static_cast<float>(kAlbwMenuColumns);
    const float cellH = (inner.H - line * static_cast<float>(kAlbwMenuRows + 1)) / static_cast<float>(kAlbwMenuRows);
    const float iconSize = std::min(cellW, cellH) * 0.78F;
    StarboardCtr::TitleOverlayRect cursorCell{};
    for (int index = 0; index < kAlbwMenuCells; ++index) {
        const AlbwMenuItemSpec& spec = kAlbwMenuItems[static_cast<size_t>(index)];
        const float x = inner.X + line + static_cast<float>(index % kAlbwMenuColumns) * (cellW + line);
        const float y = inner.Y + line + static_cast<float>(index / kAlbwMenuColumns) * (cellH + line);
        const uint8_t value = spec.Item < snapshot.Inventory.size() ? snapshot.Inventory[spec.Item] : 0U;
        const bool owned = spec.Item != AlbwInv::kNone && value != 0U;
        const bool selected = (index == menu.Cursor);
        canvas.FillRect({x, y, cellW, cellH}, selected ? palette.ParchmentSelected : palette.ParchmentCell, 6.0F * s);
        if (owned) {
            const AlbwBottleContent* bottle = AlbwBottleContentFor(snapshot, spec.Item);
            const bool bottleDrawn =
                bottle != nullptr && DrawIcon(canvas, bottle->Icon, x + cellW * 0.5F, y + cellH * 0.5F, iconSize);
            if (!bottleDrawn && !DrawIcon(canvas, ItemIcon(spec, value), x + cellW * 0.5F, y + cellH * 0.5F, iconSize)) {
                DrawCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, x + cellW * 0.5F, y + cellH * 0.40F,
                                palette.BarText, value >= 3U ? spec.UpgradedName : spec.Name);
            }
            // Subtle Rented / Nice corner tag so status reads at a glance.
            if (spec.HasRental && value == 1U) {
                canvas.FillCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.BadgeRented);
                canvas.StrokeCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.Text, 1.2F * s);
            } else if (spec.HasLv2 && value >= 3U) {
                canvas.FillCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.BadgeNice);
                canvas.StrokeCircle(x + 13.0F * s, y + 13.0F * s, 6.5F * s, palette.AccentEdge, 1.2F * s);
            }
            if (menu.ShownY == spec.Item) {
                canvas.ButtonGlyph(B::Y, x + cellW - 16.0F * s, y + 16.0F * s, 26.0F * s);
            } else if (menu.ShownX == spec.Item) {
                canvas.ButtonGlyph(B::X, x + cellW - 16.0F * s, y + 16.0F * s, 26.0F * s);
            }
        }
        if (selected) {
            cursorCell = {x, y, cellW, cellH};
        }
    }
    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }

    // Right (~35%): Carved wood sidebar with Rupees, Y/X slots, and the
    // Nintendo-styled MSBT Description Card.
    const StarboardCtr::TitleOverlayRect column{body.X + body.W - columnWidth, body.Y, columnWidth, body.H};
    DrawWoodFill(canvas, palette, column, 14.0F * s, s);
    canvas.StrokeRect(column, palette.PanelEdgeSoft, 14.0F * s, 1.8F * s);

    const float colPad = 16.0F * s;
    DrawRupees(canvas, palette, snapshot.Rupees, column.X + colPad, column.Y + 30.0F * s, s);
    const float slot = std::round(std::min(108.0F * s, (column.W - colPad * 2.0F - 18.0F * s) * 0.5F));
    const float slotY = column.Y + 56.0F * s;
    float cardY = slotY;
    if (snapshot.XUnlocked()) {
        const float slotsTotal = slot * 2.0F + 18.0F * s;
        const float slotX = column.X + (column.W - slotsTotal) * 0.5F;
        DrawSlotBox(canvas, palette, B::Y, menu.ShownY, snapshot, slotX, slotY, slot, true);
        DrawSlotBox(canvas, palette, B::X, menu.ShownX, snapshot, slotX + slot + 18.0F * s, slotY, slot, true);
        cardY = slotY + slot + 18.0F * s;
    } else if (snapshot.YUnlocked()) {
        // Hide the X slot completely until the Pouch is unlocked, matching the
        // original 3DS bottom screen instead of spoiling it greyed out.
        const float singleSlotX = column.X + (column.W - slot) * 0.5F;
        DrawSlotBox(canvas, palette, B::Y, menu.ShownY, snapshot, singleSlotX, slotY, slot, true);
        cardY = slotY + slot + 18.0F * s;
    }
    // On a fresh save before any Y-assignable item is obtained, hide both Y
    // and X slot boxes completely and let the Description Card fill cleanly.

    // Framed MSBT Description Card (inspired by Gm_MainSystemItemTutorialT).
    const StarboardCtr::TitleOverlayRect card{column.X + colPad, cardY, column.W - colPad * 2.0F,
                                              column.Y + column.H - colPad - cardY};
    canvas.FillRect(card, palette.CardBg, 12.0F * s);
    canvas.StrokeRect(card, palette.PanelEdge, 12.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, card, 20.0F * s, 0.72F);

    std::lock_guard<std::mutex> strLock(LocalizedStringsMutex());
    const AlbwLocalizedStrings& strings = LocalizedStrings();
    const AlbwMenuItemSpec& curSpec = kAlbwMenuItems[static_cast<size_t>(std::clamp(menu.Cursor, 0, kAlbwMenuCells - 1))];
    const AlbwItemDisplayInfo info = AlbwResolveItemDisplay(snapshot, curSpec, strings);
    if (info.Owned) {
        const float iconBox = 64.0F * s;
        const float iconCx = card.X + 16.0F * s + iconBox * 0.5F;
        const float iconCy = card.Y + 18.0F * s + iconBox * 0.5F;
        canvas.FillRect({card.X + 14.0F * s, card.Y + 16.0F * s, iconBox, iconBox},
                        Fade(palette.Wood, 0.85F), 10.0F * s);
        canvas.StrokeRect({card.X + 14.0F * s, card.Y + 16.0F * s, iconBox, iconBox},
                          palette.PanelEdgeSoft, 10.0F * s, 1.5F * s);
        (void)DrawIcon(canvas, info.Icon, iconCx, iconCy, iconBox * 0.84F);

        const float titleX = card.X + 26.0F * s + iconBox;
        const float titleW = std::max(60.0F * s, card.X + card.W - 14.0F * s - titleX);
        const float titleY = card.Y + 16.0F * s;
        float titleSize = 21.0F * s;
        const bool hasNewline = info.Name.find('\n') != std::string_view::npos;
        const float fullTitleW = canvas.MeasureText(TitleOverlayFont::Title, titleSize, info.Name).W;
        if (hasNewline || fullTitleW > titleW) {
            titleSize = 18.5F * s;
        }
        canvas.Text(TitleOverlayFont::Title, titleSize, titleX, titleY, palette.Accent, info.Name, titleW);

        // Estimate wrapped line count so long localized titles (e.g. French
        // "Baguette des tornades de location") never overlap the status pill or divider.
        int titleLines = 1;
        if (hasNewline) {
            for (char c : info.Name) {
                if (c == '\n') ++titleLines;
            }
        } else {
            const float curW = canvas.MeasureText(TitleOverlayFont::Title, titleSize, info.Name).W;
            if (curW > titleW) {
                titleLines = std::min(3, static_cast<int>(std::ceil(curW / (titleW * 0.92F))));
            }
        }
        const float titleBottom = titleY + static_cast<float>(titleLines) * (titleSize * 1.18F);
        float headerBottom = std::max(card.Y + 80.0F * s, titleBottom);

        if (info.Badge != AlbwItemBadge::None) {
            const AlbwChromeLabels& tr = ActiveChromeLabels();
            std::string_view badgeText = tr.Bottle;
            uint32_t badgeCol = palette.BadgeBottle;
            if (info.Badge == AlbwItemBadge::Rented) {
                badgeText = tr.Rented;
                badgeCol = palette.BadgeRented;
            } else if (info.Badge == AlbwItemBadge::Upgraded) {
                badgeText = tr.Upgraded;
                badgeCol = palette.BadgeNice;
            }
            const float bw = canvas.MeasureText(TitleOverlayFont::Text, 14.0F * s, badgeText).W + 18.0F * s;
            const float pillY = std::max(card.Y + 52.0F * s, titleBottom + 6.0F * s);
            const StarboardCtr::TitleOverlayRect pill{titleX, pillY, bw, 22.0F * s};
            canvas.FillRect(pill, badgeCol, 11.0F * s);
            DrawCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, pill.X + pill.W * 0.5F, pill.Y + 3.0F * s,
                            info.Badge == AlbwItemBadge::Upgraded ? palette.BarText : palette.Text, badgeText);
            headerBottom = std::max(headerBottom, pill.Y + pill.H);
        }

        const float divY = std::max(card.Y + 92.0F * s, headerBottom + 10.0F * s);
        canvas.FillRect({card.X + 16.0F * s, divY, card.W - 32.0F * s, 1.5F * s}, palette.PanelEdgeSoft);
        if (!info.Description.empty()) {
            const std::string desc = AlbwFormatBoundButtonTokens(info.Description, menu);
            canvas.Text(TitleOverlayFont::Text, 17.0F * s, card.X + 16.0F * s, divY + 12.0F * s, palette.Text,
                        desc, card.W - 32.0F * s);
        }
    } else {
        const std::string_view prompt =
            !strings.BannerItems.empty() ? std::string_view(strings.BannerItems)
                                         : ActiveChromeLabels().BannerItemsFallback;
        DrawFittedCentredText(canvas, TitleOverlayFont::Title, 20.0F * s, 13.0F * s, card.X + card.W * 0.5F,
                              card.Y + card.H * 0.48F, std::max(80.0F * s, card.W - 28.0F * s),
                              palette.TextSoft, prompt);
    }
}

inline void DrawGearTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                        const AlbwMenuShared& shared, const StarboardCtr::TitleOverlayRect& body, float s,
                        double seconds) {
    using StarboardCtr::TitleOverlayFont;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const int selected = std::clamp(shared.Menu.GearCursor, 0, kAlbwCollectSlotCount - 1);

    // Cohesive Switch-remake widescreen split matching the Items tab:
    // Left (~65%): Authentic unstretched 320:214 crimson Collect board (CIS_Base_00)
    //              with every icon pixel-aligned to Gm_MainSystemCollectContentsB.bflyt.
    // Right (~35%): Carved wood sidebar with framed MSBT Description Card.
    const float columnGap = 18.0F * s;
    const float columnWidth = std::round(std::clamp(body.W * 0.335F, 320.0F * s, 396.0F * s));
    const float boardW = body.W - columnWidth - columnGap;
    const StarboardCtr::TitleOverlayRect board{body.X, body.Y, boardW, body.H};

    canvas.FillRect(board, palette.GearRed, 14.0F * s);

    // Fit CIS_Base_00 (320x214) cleanly inside the left board with zero distortion.
    const float innerPad = 6.0F * s;
    const float availW = std::max(1.0F, board.W - innerPad * 2.0F);
    const float availH = std::max(1.0F, board.H - innerPad * 2.0F);
    const float px = std::min(availW / 320.0F, availH / 214.0F);
    const float artW = std::round(320.0F * px);
    const float artH = std::round(214.0F * px);
    const StarboardCtr::TitleOverlayRect art{
        std::round(board.X + (board.W - artW) * 0.5F),
        std::round(board.Y + (board.H - artH) * 0.5F),
        artW,
        artH,
    };

    const AlbwIconAtlas& atlas = IconAtlas();
    if (atlas.CollectBgTex != 0U) {
        canvas.Image(atlas.CollectBgTex, art, 0.0F, 0.0F, 1.0F, 1.0F, Rgba(255, 250, 246, 252));
    }
    canvas.StrokeRect(board, palette.PanelEdge, 14.0F * s, 2.2F * s);
    DrawDecoCorners(canvas, board, 24.0F * s, 0.85F);

    StarboardCtr::TitleOverlayRect cursorCell{};
    AlbwCollectSlotInfo selectedInfo{};

    for (int i = 0; i < kAlbwCollectSlotCount; ++i) {
        const AlbwCollectSlotInfo slot = AlbwResolveCollectSlot(snapshot, i);
        const auto [u, v] = kAlbwCollectSlotAnchors[static_cast<size_t>(i)];
        const float cx = art.X + art.W * u;
        const float cy = art.Y + art.H * v;
        float w = 0.0F;
        float h = 0.0F;
        if (slot.Zone == AlbwCollectZone::GearGrid) {
            w = std::round((i < 3 ? 42.0F : 40.0F) * px);
            h = std::round((i < 3 ? 42.0F : 36.0F) * px);
        } else if (slot.Zone == AlbwCollectZone::Pendant) {
            w = std::round(36.0F * px);
            h = std::round(36.0F * px);
        } else if (slot.Zone == AlbwCollectZone::Sage) {
            w = std::round(40.0F * px);
            h = std::round(44.0F * px);
        } else {
            w = std::round((i == 19 ? 46.0F : 34.5F) * px);
            h = std::round((i == 19 ? 42.0F : 16.0F) * px);
        }
        const StarboardCtr::TitleOverlayRect cell{std::round(cx - w * 0.5F), std::round(cy - h * 0.5F), w, h};
        const bool isSel = (i == selected);

        if (slot.Visible) {
            if (slot.Zone == AlbwCollectZone::Counter) {
                char num[16];
                if (i == 19) {
                    const float iconSz = std::round(20.0F * px);
                    (void)DrawIcon(canvas, slot.Icon, cx, cy - 7.5F * px, iconSz);
                    std::snprintf(num, sizeof(num), "%u/4", static_cast<unsigned>(slot.CounterValue));
                    const float numSz = std::max(13.5F * s, 10.5F * px);
                    DrawCentredText(canvas, TitleOverlayFont::Title, numSz, cx + 1.0F * s, cy + 4.0F * px,
                                    Rgba(22, 8, 6, 210), num);
                    DrawCentredText(canvas, TitleOverlayFont::Title, numSz, cx, cy + 3.0F * px, palette.Text, num);
                } else {
                    // Fit Rupees and material counters dead-centre horizontally
                    // and vertically inside the octagonal capsule wells on CIS_Base_00.
                    // Counter icons are alpha-trimmed to their exact visible bounds in
                    // the atlas, so visual width equals rendered quad width directly.
                    std::snprintf(num, sizeof(num), "%u", static_cast<unsigned>(slot.CounterValue));
                    const float iconSz = std::round(10.0F * px);
                    float iconW = iconSz;
                    if (const AlbwIconAtlas::Entry* entry = atlas.Find(slot.Icon);
                        entry != nullptr && entry->Width > 0U && entry->Height > 0U) {
                        const float longest = static_cast<float>(std::max(entry->Width, entry->Height));
                        iconW = iconSz * static_cast<float>(entry->Width) / longest;
                    }
                    const float numSz = std::max(10.0F * s, 8.2F * px);
                    const auto measured = canvas.MeasureText(TitleOverlayFont::Title, numSz, num);
                    const float textW = measured.W;
                    const float textH = (measured.H > 0.0F) ? measured.H : numSz;
                    const float gap = 2.6F * px;
                    const float totalW = iconW + gap + textW;
                    const float startX = cx - totalW * 0.5F;
                    const float textX = startX + iconW + gap;
                    const float iconY = cy;
                    const float textY = cy - textH * 0.50F;
                    (void)DrawIcon(canvas, slot.Icon, startX + iconW * 0.5F, iconY, iconSz);
                    canvas.Text(TitleOverlayFont::Title, numSz, textX + 1.0F * s, textY + 1.0F * s,
                                Rgba(22, 8, 6, 210), num);
                    canvas.Text(TitleOverlayFont::Title, numSz, textX, textY, palette.Text, num);
                }
            } else {
                const float iconSz = (slot.Zone == AlbwCollectZone::GearGrid)
                                         ? (i < 3 ? 40.0F * px : 35.0F * px)
                                         : ((slot.Zone == AlbwCollectZone::Pendant) ? 33.0F * px : 38.0F * px);
                if (!DrawIcon(canvas, slot.Icon, cx, cy, iconSz)) {
                    DrawCentredText(canvas, TitleOverlayFont::Text, 12.0F * s, cx, cy - 7.0F * s, palette.Text,
                                    slot.FallbackName);
                }
                if (slot.ShowGreatSpinBadge) {
                    (void)DrawIcon(canvas, "CIS_PowerUpSword_00", cx - 13.0F * px, cy - 14.0F * px, 17.0F * px);
                }
            }
        }
        if (isSel) {
            cursorCell = cell;
            selectedInfo = slot;
        }
    }

    if (cursorCell.W > 0.0F) {
        DrawCursor(canvas, palette, cursorCell, s, seconds);
    }

    // Right (~35%): Carved wood sidebar + Nintendo-styled MSBT Description Card.
    const StarboardCtr::TitleOverlayRect column{body.X + body.W - columnWidth, body.Y, columnWidth, body.H};
    DrawWoodFill(canvas, palette, column, 14.0F * s, s);
    canvas.StrokeRect(column, palette.PanelEdgeSoft, 14.0F * s, 1.8F * s);

    const float colPad = 16.0F * s;
    const StarboardCtr::TitleOverlayRect card{column.X + colPad, column.Y + colPad, column.W - colPad * 2.0F,
                                              column.H - colPad * 2.0F};
    canvas.FillRect(card, palette.CardBg, 12.0F * s);
    canvas.StrokeRect(card, palette.PanelEdge, 12.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, card, 20.0F * s, 0.72F);

    std::lock_guard<std::mutex> strLock(LocalizedStringsMutex());
    const AlbwLocalizedStrings& strings = LocalizedStrings();
    if (selectedInfo.Visible) {
        const bool isSage = (selectedInfo.Zone == AlbwCollectZone::Sage);
        const float boxH = std::round((isSage ? 124.0F : 96.0F) * s);
        const float boxW = std::round(isSage ? boxH * 0.80F : boxH);
        const StarboardCtr::TitleOverlayRect preview{
            std::round(card.X + (card.W - boxW) * 0.5F),
            card.Y + 22.0F * s,
            boxW,
            boxH,
        };
        canvas.FillRect(preview, Fade(palette.GearRed, 0.78F), 12.0F * s);
        canvas.StrokeRect(preview, palette.PanelEdgeSoft, 12.0F * s, 1.8F * s);
        (void)DrawIcon(canvas, selectedInfo.DetailIcon, preview.X + preview.W * 0.5F, preview.Y + preview.H * 0.5F,
                       std::min(preview.W, preview.H) * 0.86F);
        if (selectedInfo.ShowGreatSpinBadge) {
            (void)DrawIcon(canvas, "CIS_PowerUpSword_00", preview.X + 20.0F * s, preview.Y + 20.0F * s, 28.0F * s);
        }

        const float titleY = preview.Y + preview.H + 16.0F * s;
        const std::string_view title = strings.GearText(selectedInfo.NameLabel, selectedInfo.FallbackName);
        float gearTitleSz = 23.0F * s;
        const float gearTitleW = canvas.MeasureText(TitleOverlayFont::Title, gearTitleSz, title).W;
        const float maxGearTitleW = std::max(80.0F * s, card.W - 28.0F * s);
        if (gearTitleW > maxGearTitleW) {
            gearTitleSz = std::max(16.0F * s, gearTitleSz * (maxGearTitleW / gearTitleW));
        }
        DrawCentredText(canvas, TitleOverlayFont::Title, gearTitleSz, card.X + card.W * 0.5F, titleY, palette.Accent,
                        title);

        // Optional crisp status pill for counters / Great Spin / Rescued Sages.
        const AlbwChromeLabels& tr = ActiveChromeLabels();
        float divY = titleY + 36.0F * s;
        char badgeBuf[48] = {};
        std::string_view badgeText;
        uint32_t badgeCol = palette.Wood;
        if (selectedInfo.HasCounter) {
            if (selected == 19) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%u / 4 %.*s",
                              static_cast<unsigned>(selectedInfo.CounterValue),
                              static_cast<int>(tr.PiecesFmt.size()), tr.PiecesFmt.data());
            } else if (selected == 21) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%u / 100 %.*s",
                              static_cast<unsigned>(selectedInfo.CounterValue),
                              static_cast<int>(tr.FoundFmt.size()), tr.FoundFmt.data());
            } else {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "%.*s: %u",
                              static_cast<int>(tr.HeldFmt.size()), tr.HeldFmt.data(),
                              static_cast<unsigned>(selectedInfo.CounterValue));
            }
            badgeText = badgeBuf;
        } else if (selectedInfo.ShowGreatSpinBadge) {
            badgeText = tr.GreatSpinLearned;
            badgeCol = palette.BadgeNice;
        } else if (isSage) {
            badgeText = tr.SageRescued;
            badgeCol = palette.BadgeBottle;
        }
        if (!badgeText.empty()) {
            const float maxPillW = std::max(80.0F * s, card.W - 28.0F * s);
            const float rawBw = canvas.MeasureText(TitleOverlayFont::Text, 14.0F * s, badgeText).W + 20.0F * s;
            const float bw = std::min(maxPillW, rawBw);
            const StarboardCtr::TitleOverlayRect pill{
                std::round(card.X + (card.W - bw) * 0.5F),
                titleY + 34.0F * s,
                bw,
                24.0F * s,
            };
            canvas.FillRect(pill, badgeCol, 12.0F * s);
            canvas.StrokeRect(pill, palette.PanelEdgeSoft, 12.0F * s, 1.2F * s);
            DrawFittedCentredText(canvas, TitleOverlayFont::Text, 14.0F * s, 10.5F * s,
                                  pill.X + pill.W * 0.5F, pill.Y + pill.H * 0.5F,
                                  std::max(40.0F * s, pill.W - 14.0F * s),
                                  selectedInfo.ShowGreatSpinBadge ? palette.BarText : palette.Text, badgeText);
            divY = pill.Y + pill.H + 14.0F * s;
        }

        canvas.FillRect({card.X + 18.0F * s, divY, card.W - 36.0F * s, 1.5F * s}, palette.PanelEdgeSoft);

        std::string_view rawDesc = strings.GearText(selectedInfo.DescLabel, "");
        if (!rawDesc.empty()) {
            std::string desc = selectedInfo.FormatMaiamaiHeld
                                   ? AlbwLocalizedStrings::FormatCount(rawDesc, snapshot.MaiamaisHeld)
                                   : std::string(rawDesc);
            desc = AlbwFormatBoundButtonTokens(desc, shared.Menu);
            canvas.Text(TitleOverlayFont::Text, 17.5F * s, card.X + 18.0F * s, divY + 14.0F * s, palette.Text, desc,
                        card.W - 36.0F * s);
        }
    } else {
        const std::string_view prompt =
            !strings.BannerGear.empty() ? std::string_view(strings.BannerGear)
                                        : ActiveChromeLabels().BannerGearFallback;
        DrawFittedCentredText(canvas, TitleOverlayFont::Title, 21.0F * s, 13.0F * s, card.X + card.W * 0.5F,
                              card.Y + card.H * 0.50F, std::max(80.0F * s, card.W - 28.0F * s),
                              palette.TextSoft, prompt);
    }
}

inline void DrawSystemTab(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                          const AlbwMenuShared& shared, const AlbwMenuLayout& layout, float s, double seconds) {
    using StarboardCtr::TitleOverlayFont;
    const StarboardCtr::TitleOverlayRect& body = layout.Body;
    DrawWoodFill(canvas, palette, body, 14.0F * s, s);
    canvas.StrokeRect(body, palette.PanelEdgeSoft, 14.0F * s, 2.0F * s);
    DrawDecoCorners(canvas, body, 26.0F * s, 0.78F);

    const AlbwChromeLabels& tr = ActiveChromeLabels();
    const std::array<std::string_view, kAlbwSystemOptionCount> kOptions{{
        tr.Continue,
        tr.Settings,
        tr.ReturnToTitle,
    }};

    const int selected = std::clamp(shared.Menu.SystemCursor, 0, kAlbwSystemOptionCount - 1);
    for (int i = 0; i < kAlbwSystemOptionCount; ++i) {
        const auto& card = layout.SystemCards[static_cast<size_t>(i)];
        const bool isSel = (i == selected);
        canvas.FillRect(card, isSel ? palette.CardBg : palette.WoodDark, 14.0F * s);
        canvas.StrokeRect(card, isSel ? palette.Accent : palette.PanelEdgeSoft, 14.0F * s,
                          isSel ? 2.5F * s : 1.5F * s);
        DrawFittedCentredText(canvas, TitleOverlayFont::Title, 25.0F * s, 15.0F * s,
                              card.X + card.W * 0.5F, card.Y + card.H * 0.5F,
                              std::max(80.0F * s, card.W - 28.0F * s),
                              isSel ? palette.Accent : palette.Text, kOptions[static_cast<size_t>(i)]);
        if (isSel) {
            DrawCursor(canvas, palette, card, s, seconds);
        }
    }
}

inline void FillAround(StarboardCtr::TitleOverlayCanvas& canvas, uint32_t colour,
                       const StarboardCtr::TitleOverlayRect& hole, float width, float height, float reach = 0.0F) {
    const float x0 = -width * reach;
    const float y0 = -height * reach;
    const float x1 = width * (1.0F + reach);
    const float y1 = height * (1.0F + reach);
    const float left = std::clamp(hole.X, x0, x1);
    const float top = std::clamp(hole.Y, y0, y1);
    const float right = std::clamp(hole.X + hole.W, left, x1);
    const float bottom = std::clamp(hole.Y + hole.H, top, y1);
    if (top > y0) canvas.FillRect({x0, y0, x1 - x0, top - y0}, colour);
    if (bottom < y1) canvas.FillRect({x0, bottom, x1 - x0, y1 - bottom}, colour);
    if (left > x0 && bottom > top) canvas.FillRect({x0, top, left - x0, bottom - top}, colour);
    if (right < x1 && bottom > top) canvas.FillRect({right, top, x1 - right, bottom - top}, colour);
}

// A canvas wrapper for smooth corner-minimap <-> full-map flight transitions,
// supporting an explicit 4-component ScreenRegion target so 1:1 round minimap
// morphs smoothly into the wider MapRect with zero aspect jump.
class FlightCanvas final : public StarboardCtr::TitleOverlayCanvas {
  public:
    FlightCanvas(StarboardCtr::TitleOverlayCanvas& inner, float scale, float offsetX, float offsetY, float alpha,
                 bool round, const StarboardCtr::TitleOverlayRect* screenTargetOverride = nullptr) noexcept
        : mInner(inner), mScale(scale), mOffsetX(offsetX), mOffsetY(offsetY), mAlpha(alpha), mRound(round),
          mScreenTargetOverride(screenTargetOverride) {}

    [[nodiscard]] float Width() const noexcept override { return mInner.Width(); }
    [[nodiscard]] float Height() const noexcept override { return mInner.Height(); }
    void FillRect(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding = 0.0F) override {
        mInner.FillRect(Rect(rect), Fade(colour, mAlpha), rounding * mScale);
    }
    void FillRectCorners(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding,
                         uint32_t corners) override {
        mInner.FillRectCorners(Rect(rect), Fade(colour, mAlpha), rounding * mScale, corners);
    }
    void StrokeRect(const StarboardCtr::TitleOverlayRect& rect, uint32_t colour, float rounding = 0.0F,
                    float thickness = 1.0F) override {
        mInner.StrokeRect(Rect(rect), Fade(colour, mAlpha), rounding * mScale, thickness * mScale);
    }
    void FillCircle(float cx, float cy, float radius, uint32_t colour) override {
        mInner.FillCircle(X(cx), Y(cy), radius * mScale, Fade(colour, mAlpha));
    }
    void StrokeCircle(float cx, float cy, float radius, uint32_t colour, float thickness = 1.0F) override {
        mInner.StrokeCircle(X(cx), Y(cy), radius * mScale, Fade(colour, mAlpha), thickness * mScale);
    }
    void FillTriangle(float ax, float ay, float bx, float by, float cx, float cy, uint32_t colour) override {
        mInner.FillTriangle(X(ax), Y(ay), X(bx), Y(by), X(cx), Y(cy), Fade(colour, mAlpha));
    }
    [[nodiscard]] StarboardCtr::TitleOverlaySize MeasureText(StarboardCtr::TitleOverlayFont font, float size,
                                                            std::string_view text) override {
        StarboardCtr::TitleOverlaySize measured = mInner.MeasureText(font, size * mScale, text);
        measured.W /= mScale;
        measured.H /= mScale;
        return measured;
    }
    void Text(StarboardCtr::TitleOverlayFont font, float size, float x, float y, uint32_t colour,
              std::string_view text, float wrapWidth = 0.0F) override {
        mInner.Text(font, size * mScale, X(x), Y(y), Fade(colour, mAlpha), text, wrapWidth * mScale);
    }
    void Image(uint32_t texture, const StarboardCtr::TitleOverlayRect& rect, float u0, float v0, float u1, float v1,
               uint32_t tint = 0xFFFFFFFFU) override {
        mInner.Image(texture, Rect(rect), u0, v0, u1, v1, Fade(tint, mAlpha));
    }
    void ButtonGlyph(uint32_t button, float cx, float cy, float size, float alpha = 1.0F) override {
        mInner.ButtonGlyph(button, X(cx), Y(cy), size * mScale, alpha * mAlpha);
    }
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion& region) override {
        StarboardCtr::TitleOverlayScreenRegion moved = region;
        moved.Target = (mScreenTargetOverride != nullptr) ? *mScreenTargetOverride : Rect(region.Target);
        moved.Round = mRound;
        mInner.ScreenRegion(moved);
    }

  private:
    [[nodiscard]] float X(float x) const noexcept { return mOffsetX + x * mScale; }
    [[nodiscard]] float Y(float y) const noexcept { return mOffsetY + y * mScale; }
    [[nodiscard]] StarboardCtr::TitleOverlayRect Rect(const StarboardCtr::TitleOverlayRect& rect) const noexcept {
        return {X(rect.X), Y(rect.Y), rect.W * mScale, rect.H * mScale};
    }

    StarboardCtr::TitleOverlayCanvas& mInner;
    float mScale;
    float mOffsetX;
    float mOffsetY;
    float mAlpha;
    bool mRound;
    const StarboardCtr::TitleOverlayRect* mScreenTargetOverride;
};

inline void DrawMapPicture(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const StarboardCtr::TitleOverlayRect& target, const AlbwMapCrop& source, float s) {
    StarboardCtr::TitleOverlayScreenRegion region;
    region.Target = target;
    region.SourceLeft = source.Left;
    region.SourceTop = source.Top;
    region.SourceRight = source.Right;
    region.SourceBottom = source.Bottom;
    canvas.ScreenRegion(region);
    canvas.StrokeRect({target.X - 3.0F * s, target.Y - 3.0F * s, target.W + 6.0F * s, target.H + 6.0F * s},
                      palette.MapEdge, 0.0F, 5.0F * s);
    canvas.StrokeRect({target.X - 6.0F * s, target.Y - 6.0F * s, target.W + 12.0F * s, target.H + 12.0F * s},
                      palette.PanelShade, 0.0F, 1.5F * s);
}

inline void DrawMapPointer(StarboardCtr::TitleOverlayCanvas& canvas, const MenuPalette& palette,
                           const AlbwMenuLayout& layout, const AlbwMenuShared& shared) {
    namespace B = StarboardCtr::TitleOverlayButton;
    const AlbwMenuState& menu = shared.Menu;
    const float s = layout.S;
    const float cropW = static_cast<float>(layout.MapCrop.Right - layout.MapCrop.Left);
    const float cropH = static_cast<float>(layout.MapCrop.Bottom - layout.MapCrop.Top);
    const auto toX = [&](float mapX) noexcept {
        return layout.MapRect.X + (mapX - static_cast<float>(layout.MapCrop.Left)) / cropW * layout.MapRect.W;
    };
    const auto toY = [&](float mapY) noexcept {
        return layout.MapRect.Y + (mapY - static_cast<float>(layout.MapCrop.Top)) / cropH * layout.MapRect.H;
    };
    const auto shown = [&](float mapX, float mapY) noexcept {
        return mapX >= layout.MapCrop.Left && mapX <= layout.MapCrop.Right && mapY >= layout.MapCrop.Top &&
               mapY <= layout.MapCrop.Bottom;
    };
    const bool warpMode = shared.Snapshot.WarpActive || menu.WarpPending;
    if (!warpMode && !AlbwIsDungeon(shared.Snapshot.World)) {
        const float zoomX = static_cast<float>(kAlbwMapZoomX) + 15.5F;
        const float zoomY = static_cast<float>(kAlbwMapZoomY) + 15.5F;
        const float kinstaX = static_cast<float>(kAlbwMapKinstaX) + 17.0F;
        const float kinstaY = static_cast<float>(kAlbwMapKinstaY) + 15.0F;
        const float pinX = static_cast<float>(kAlbwMapPinHolderX) - 12.0F;
        const float pinY = static_cast<float>(kAlbwMapPinHolderY) + 24.0F;
        if (!shared.Snapshot.KinstaTutorialActive && !shared.Snapshot.KinstaMapActive && shown(zoomX, zoomY)) {
            canvas.ButtonGlyph(menu.MapView.Zoomed() ? menu.ZoomOutGlyph : menu.ZoomInGlyph,
                               toX(zoomX), toY(zoomY), 26.0F * s);
        }
        if ((shared.Snapshot.MotherMaiamaiMet || shared.Snapshot.KinstaTutorialActive) && shown(kinstaX, kinstaY)) {
            canvas.ButtonGlyph(menu.BootsGlyph, toX(kinstaX), toY(kinstaY), 26.0F * s);
        }
        if (!shared.Snapshot.KinstaTutorialActive && !shared.Snapshot.KinstaMapActive && shown(pinX, pinY)) {
            canvas.ButtonGlyph(B::X, toX(pinX), toY(pinY), 26.0F * s);
        }
    }
    if (menu.MapFinger || !shown(menu.MapCursorX, menu.MapCursorY)) {
        return;
    }
    const float cx = toX(menu.MapCursorX);
    const float cy = toY(menu.MapCursorY);
    const float radius = (menu.MapTouching ? 9.0F : 14.0F) * s;
    canvas.StrokeCircle(cx, cy, radius, palette.AccentEdge, 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, palette.Accent, 3.0F * s);
    canvas.FillCircle(cx, cy, 4.0F * s, palette.AccentEdge);
    canvas.FillCircle(cx, cy, 2.5F * s, palette.Accent);
    if (!menu.MapTouching && !menu.WarpConfirmedLatched) {
        canvas.ButtonGlyph(B::A, cx + 22.0F * s, cy + 22.0F * s, 22.0F * s);
    }
}

void DrawMenu(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
              const AlbwMapCrop* flightCrop, float reach) {
    using StarboardCtr::TitleOverlayFont;
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwMenuState& menu = shared.Menu;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    EnsureIconAtlas(shared.Snapshot.Region, false);

    const bool warpTopStillVisible = shared.Snapshot.WarpTopUiActive || menu.WarpTopUiTailFrames > 0U;
    if (menu.Tab == AlbwMenuTab::Map && menu.WarpConfirmedLatched && !warpTopStillVisible) {
        return;
    }
    const bool warpMode = (menu.Tab == AlbwMenuTab::Map) &&
                          (shared.Snapshot.WarpActive || menu.WarpPending ||
                           (menu.WarpConfirmedLatched && warpTopStillVisible));
    const bool warpCancelling =
        menu.WarpSawInteractive && shared.Snapshot.WarpActive && !menu.WarpConfirmedLatched &&
        ((shared.Snapshot.WarpMapState == 3U && !shared.Snapshot.WarpConfirmActive) ||
         shared.Snapshot.WarpMapState == 4U);
    const bool showWarpChrome = warpMode && !warpCancelling;
    const bool warpSlideLock =
        (shared.Snapshot.WarpActive &&
         (shared.Snapshot.WarpMapState == 1U || shared.Snapshot.WarpMapState == 2U || menu.WarpConfirmedLatched)) ||
        (menu.WarpConfirmedLatched && warpTopStillVisible);
    const bool warpSlideOpening = shared.Snapshot.WarpActive && shared.Snapshot.WarpMapState == 0U;
    const bool warpCropActive =
        (menu.Tab == AlbwMenuTab::Map) && !AlbwIsDungeon(shared.Snapshot.World) &&
        (warpSlideLock || warpSlideOpening || menu.WarpSlideX > 0.0F);
    AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, shared.Snapshot.World, menu.Tab,
                                                  warpCropActive, shared.Snapshot.KinstaMapActive);
    if (flightCrop != nullptr) {
        layout.MapCrop = *flightCrop;
    } else if (warpCropActive) {
        // Use menu.WarpSlideX directly: HandleInput already leads LowerMarks
        // by one guest-frame velocity step (recomputing from stale MapView here
        // would undo the lead on cancel and add a 1-frame slide bump).
        const float slideX =
            warpSlideLock ? static_cast<float>(kAlbwWarpMapScrollLeft) : menu.WarpSlideX;
        layout.MapCrop.Left = static_cast<float>(kAlbwMapScrollLeft) + slideX;
        layout.MapCrop.Right = static_cast<float>(kAlbwMapScrollRight) + slideX;
    }
    const StarboardCtr::TitleOverlayRect& panel = layout.Panel;
    const StarboardCtr::TitleOverlayRect& body = layout.Body;

    if (menu.Tab == AlbwMenuTab::Map) {
        const float mapX = layout.MapRect.X;
        const float mapY = layout.MapRect.Y;
        const float mapRight = mapX + layout.MapRect.W;
        const float mapBottom = mapY + layout.MapRect.H;
        // During Fast Travel, use an opaque dark backdrop outside the panel so
        // ALBW's upper-screen 4:3 warp scrim never peeks through the margins.
        const uint32_t dimCol = warpMode ? Rgba(8, 12, 10, 242) : palette.Dim;
        FillAround(canvas, dimCol, layout.MapRect, width, height, reach);
        namespace Corner = StarboardCtr::TitleOverlayCorner;
        canvas.FillRectCorners({panel.X, panel.Y, panel.W, mapY - panel.Y}, palette.Panel, 18.0F * s, Corner::Top);
        canvas.FillRectCorners({panel.X, mapBottom, panel.W, panel.Y + panel.H - mapBottom}, palette.Panel,
                               18.0F * s, Corner::Bottom);
        canvas.FillRect({panel.X, mapY, mapX - panel.X, layout.MapRect.H}, palette.Panel);
        canvas.FillRect({mapRight, mapY, panel.X + panel.W - mapRight, layout.MapRect.H}, palette.Panel);
    } else {
        canvas.FillRect({0.0F, 0.0F, width, height}, palette.Dim);
        canvas.FillRect(panel, palette.Panel, 18.0F * s);
        const AlbwIconAtlas& atlas = IconAtlas();
        if (atlas.WoodTex != 0U) {
            canvas.Image(atlas.WoodTex, {panel.X + 4.0F * s, panel.Y + 4.0F * s, panel.W - 8.0F * s, panel.H - 8.0F * s},
                         0.0F, 0.0F, 1.0F, 1.0F, Rgba(180, 140, 95, 42));
        }
    }
    canvas.StrokeRect(panel, palette.PanelEdge, 18.0F * s, 3.0F * s);
    canvas.StrokeRect({panel.X + 5.0F * s, panel.Y + 5.0F * s, panel.W - 10.0F * s, panel.H - 10.0F * s},
                      palette.PanelShade, 14.0F * s, 1.5F * s);

    // Header bar.
    const AlbwChromeLabels& tr = ActiveChromeLabels();
    std::string warpCaptionStr;
    std::string warpNoVanesStr;
    std::string warpCancelStr;
    if (showWarpChrome) {
        std::lock_guard<std::mutex> strLock(LocalizedStringsMutex());
        const AlbwLocalizedStrings& strings = LocalizedStrings();
        warpCaptionStr = std::string(strings.WarpCaptionText(tr.FastTravel));
        warpNoVanesStr = std::string(strings.WarpNoVanesText());
        warpCancelStr = std::string(strings.WarpCancelText(tr.Cancel));
    }
    const std::string_view warpCancelLabel = !warpCancelStr.empty() ? std::string_view(warpCancelStr) : tr.Cancel;
    const bool warpVaneSelected =
        showWarpChrome && (shared.Snapshot.WarpMapState == 2U || menu.WarpConfirmedLatched);
    DrawHeaderPill(canvas, palette, layout.ClosePill, B::B, showWarpChrome ? warpCancelLabel : tr.Close, s);
    if (menu.Tab == AlbwMenuTab::Map) {
        if (showWarpChrome) {
            const std::string_view heading =
                !warpCaptionStr.empty() ? std::string_view(warpCaptionStr) : tr.FastTravel;
            const float titleCx = panel.X + panel.W * 0.5F;
            const auto measured = canvas.MeasureText(TitleOverlayFont::Title, 22.0F * s, heading);
            (void)DrawIcon(canvas, "II_Warp32_01", titleCx - measured.W * 0.5F - 20.0F * s,
                           layout.ClosePill.Y + layout.ClosePill.H * 0.5F, 26.0F * s);
            DrawCentredText(canvas, TitleOverlayFont::Title, 22.0F * s, titleCx + 10.0F * s,
                            layout.ClosePill.Y + 4.5F * s, palette.Accent, heading);
        } else {
            DrawCentredText(canvas, TitleOverlayFont::Title, 24.0F * s, panel.X + panel.W * 0.5F,
                            layout.ClosePill.Y + 3.0F * s, palette.Accent, tr.Map);
            if (!AlbwIsDungeon(shared.Snapshot.World) &&
                (shared.Snapshot.KinstaTutorialActive ||
                 (shared.Snapshot.MotherMaiamaiMet && shared.Snapshot.MainSystemStep == 0U))) {
                DrawHeaderPill(canvas, palette, layout.MaiamaiPill, menu.BootsGlyph, tr.Maiamai, s,
                               "II_Kinsuta32_00");
                if (shared.Snapshot.KinstaMapActive || shared.Snapshot.KinstaTutorialActive) {
                    const float pulse = 0.55F + 0.45F * static_cast<float>(std::sin(seconds * 5.2));
                    canvas.StrokeRect(layout.MaiamaiPill, Fade(palette.Accent, pulse),
                                      layout.MaiamaiPill.H * 0.5F, 2.2F * s);
                }
            }
            if (!menu.KinstaTutorialOpened) {
                DrawHeaderPill(canvas, palette, layout.SwitchPill, B::Plus, tr.Menu, s);
            }
            if (!menu.KinstaTutorialOpened && !shared.Snapshot.KinstaMapActive &&
                AlbwIsOverworld(shared.Snapshot.World) && shared.Snapshot.Owns(AlbwInv::kBell) &&
                (shared.Snapshot.CanFastTravel || menu.WarpSlideX > 0.0F)) {
                DrawHeaderPill(canvas, palette, layout.BellPill, B::Y, tr.FastTravel, s, "II_Warp32_01");
            }
        }
    } else {
        const std::array<std::string_view, 3U> kPauseTabs{tr.Items, tr.Gear, tr.System};
        const float pillH = layout.PauseTabs[0].H;
        const float tabY = layout.PauseTabs[0].Y;
        const float tabsX = layout.PauseTabs[0].X;
        const float tabsW = layout.PauseTabs[2].X + layout.PauseTabs[2].W - tabsX;
        for (size_t i = 0U; i < kPauseTabs.size(); ++i) {
            const bool active = static_cast<size_t>(menu.Tab) == i + 1U;
            const auto& r = layout.PauseTabs[i];
            canvas.FillRect(r, active ? palette.PanelEdge : palette.WoodDark, pillH * 0.5F);
            if (!active) {
                canvas.StrokeRect(r, palette.PanelEdgeSoft, pillH * 0.5F, 1.4F * s);
            }
            DrawFittedCentredText(canvas, TitleOverlayFont::Title, 21.0F * s, 12.5F * s,
                                  r.X + r.W * 0.5F, r.Y + r.H * 0.5F,
                                  std::max(44.0F * s, r.W - 18.0F * s),
                                  active ? palette.BarText : palette.TextSoft, kPauseTabs[i]);
        }
        canvas.ButtonGlyph(B::L, tabsX - 26.0F * s, tabY + pillH * 0.5F, 26.0F * s);
        canvas.ButtonGlyph(B::R, tabsX + tabsW + 26.0F * s, tabY + pillH * 0.5F, 26.0F * s);
        DrawHeaderPill(canvas, palette, layout.SwitchPill, B::Minus, tr.Map, s);
    }

    switch (menu.Tab) {
    case AlbwMenuTab::Items:
        DrawItemsTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::Gear:
        DrawGearTab(canvas, palette, shared, body, s, seconds);
        break;
    case AlbwMenuTab::System:
        DrawSystemTab(canvas, palette, shared, layout, s, seconds);
        break;
    case AlbwMenuTab::Map:
        DrawMapPicture(canvas, palette, layout.MapRect, layout.MapCrop, s);
        DrawMapPointer(canvas, palette, layout, shared);
        // Authentic 3DS-inspired Fast Travel destination & action banner along
        // the lower scroll border (zero Weather Vanes covered): displays the
        // live localized Weather Vane name (from Gm_SelectWarpPointT), D-Pad
        // vane stepping arrows, and a bold gold (A) Fly Here CTA button.
        if (showWarpChrome) {
            const float bannerH = 44.0F * s;
            const float bannerY = layout.MapRect.Y + layout.MapRect.H - bannerH - 5.0F * s;
            const float bannerCx = layout.MapRect.X + layout.MapRect.W * 0.5F;
            const float pulse = 0.5F + 0.5F * static_cast<float>(std::sin(seconds * 5.2));
            const float textSz = 19.0F * s;
            const float glyphSz = 24.0F * s;
            const bool noVanes = shared.Snapshot.WarpActive && shared.Snapshot.WarpUnlockedCount == 0U &&
                                 shared.Snapshot.WarpMapState == 1U;
            if (noVanes) {
                const float rawW = canvas.MeasureText(TitleOverlayFont::Title, 17.5F * s, warpNoVanesStr).W;
                const float w = std::min(panel.W - 44.0F * s, rawW + 44.0F * s);
                const StarboardCtr::TitleOverlayRect box{
                    std::round(bannerCx - w * 0.5F), std::round(bannerY), std::round(w), std::round(bannerH)};
                canvas.FillRect(box, Rgba(24, 16, 10, 238), bannerH * 0.5F);
                canvas.StrokeRect(box, palette.PanelEdgeSoft, bannerH * 0.5F, 1.6F * s);
                DrawFittedCentredText(canvas, TitleOverlayFont::Title, 17.5F * s, 12.0F * s, bannerCx,
                                      box.Y + box.H * 0.5F, std::max(80.0F * s, box.W - 28.0F * s),
                                      palette.Text, warpNoVanesStr);
            } else if (warpVaneSelected) {
                const std::string_view destName = shared.Snapshot.WarpDestinationText();
                const bool hasDest = !destName.empty();
                const auto flySz = canvas.MeasureText(TitleOverlayFont::Title, textSz, tr.FlyHere);
                const float ctaPadX = 16.0F * s;
                const float ctaW = ctaPadX * 2.0F + glyphSz + 8.0F * s + flySz.W;
                const float ctaH = 34.0F * s;
                float destBlockW = 0.0F;
                std::string destDisplay;
                if (hasDest) {
                    destDisplay = "<  ";
                    destDisplay.append(destName);
                    destDisplay.append("  >");
                    const auto destSz = canvas.MeasureText(TitleOverlayFont::Title, 19.5F * s, destDisplay);
                    destBlockW = glyphSz + 8.0F * s + destSz.W + 18.0F * s;
                }
                const float padX = 18.0F * s;
                const float bannerW =
                    std::min(panel.W - 36.0F * s, padX * 2.0F + destBlockW + ctaW);
                const StarboardCtr::TitleOverlayRect banner{
                    std::round(bannerCx - bannerW * 0.5F), std::round(bannerY), std::round(bannerW),
                    std::round(bannerH)};
                canvas.FillRect({banner.X + 2.0F * s, banner.Y + 3.0F * s, banner.W, banner.H},
                                Rgba(4, 8, 6, 180), banner.H * 0.5F);
                canvas.FillRect(banner, Rgba(34, 24, 14, 246), banner.H * 0.5F);
                canvas.StrokeRect(banner, Fade(palette.Accent, 0.80F + 0.20F * pulse),
                                  banner.H * 0.5F, 2.2F * s);
                const float cy = banner.Y + banner.H * 0.5F;
                float cxCur = banner.X + padX;
                if (hasDest) {
                    canvas.ButtonGlyph(B::Left, cxCur + glyphSz * 0.5F, cy, glyphSz * 0.90F);
                    cxCur += glyphSz + 8.0F * s;
                    const auto destSz = canvas.MeasureText(TitleOverlayFont::Title, 19.5F * s, destDisplay);
                    canvas.Text(TitleOverlayFont::Title, 19.5F * s, cxCur, cy - destSz.H * 0.5F,
                                palette.Text, destDisplay);
                    cxCur += destSz.W + 18.0F * s;
                }
                const StarboardCtr::TitleOverlayRect cta{
                    std::round(cxCur), std::round(cy - ctaH * 0.5F), std::round(ctaW), std::round(ctaH)};
                canvas.FillRect(cta, Fade(palette.Accent, 0.90F + 0.10F * pulse), ctaH * 0.5F);
                canvas.StrokeRect(cta, Rgba(255, 248, 200, 240), ctaH * 0.5F, 1.6F * s);
                canvas.ButtonGlyph(B::A, cta.X + ctaPadX + glyphSz * 0.5F, cy, glyphSz * 0.92F);
                canvas.Text(TitleOverlayFont::Title, textSz, cta.X + ctaPadX + glyphSz + 8.0F * s,
                            cy - flySz.H * 0.5F, palette.BarText, tr.FlyHere);
            } else {
                const auto aText = canvas.MeasureText(TitleOverlayFont::Title, textSz, tr.SelectWeatherVane);
                const auto bText = canvas.MeasureText(TitleOverlayFont::Title, textSz, warpCancelLabel);
                const float padX = 20.0F * s;
                const float itemGap = 24.0F * s;
                const float aItemW = glyphSz * 2.0F + 12.0F * s + aText.W;
                const float bItemW = glyphSz + 8.0F * s + bText.W;
                const float bannerW = std::min(panel.W - 36.0F * s, padX * 2.0F + aItemW + itemGap + bItemW);
                const StarboardCtr::TitleOverlayRect banner{
                    std::round(bannerCx - bannerW * 0.5F), std::round(bannerY), std::round(bannerW),
                    std::round(bannerH)};
                canvas.FillRect({banner.X + 2.0F * s, banner.Y + 3.0F * s, banner.W, banner.H},
                                Rgba(4, 8, 6, 170), banner.H * 0.5F);
                canvas.FillRect(banner, Rgba(28, 22, 16, 238), banner.H * 0.5F);
                canvas.StrokeRect(banner, palette.PanelEdgeSoft, banner.H * 0.5F, 1.8F * s);
                const float cy = banner.Y + banner.H * 0.5F;
                float cxCur = banner.X + padX;
                canvas.ButtonGlyph(B::Right, cxCur + glyphSz * 0.5F, cy, glyphSz * 0.90F);
                cxCur += glyphSz + 4.0F * s;
                canvas.ButtonGlyph(B::A, cxCur + glyphSz * 0.5F, cy, glyphSz * 0.92F);
                cxCur += glyphSz + 8.0F * s;
                canvas.Text(TitleOverlayFont::Title, textSz, cxCur, cy - aText.H * 0.5F,
                            palette.Text, tr.SelectWeatherVane);
                cxCur += aText.W + itemGap;
                canvas.ButtonGlyph(B::B, cxCur + glyphSz * 0.5F, cy, glyphSz * 0.92F);
                cxCur += glyphSz + 8.0F * s;
                canvas.Text(TitleOverlayFont::Title, textSz, cxCur, cy - bText.H * 0.5F,
                            palette.TextSoft, warpCancelLabel);
            }
        } else if (!AlbwIsDungeon(shared.Snapshot.World)) {
            const float leftW = layout.MapRect.X - panel.X - 24.0F * s;
            const float rightX = layout.MapRect.X + layout.MapRect.W + 14.0F * s;
            const float rightW = panel.X + panel.W - rightX - 14.0F * s;
            if (leftW >= 125.0F * s && !menu.KinstaTutorialOpened) {
                const float hx = panel.X + 20.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 64.0F * s;
                const float maxLeftTxt = std::max(40.0F * s, (layout.MapRect.X - 8.0F * s) - (hx + 36.0F * s));
                if (shared.Snapshot.PinMenuActive) {
                    canvas.ButtonGlyph(B::L, hx + 16.0F * s, hy, 24.0F * s);
                    canvas.ButtonGlyph(B::R, hx + 44.0F * s, hy, 24.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 64.0F * s, hy,
                                       std::max(32.0F * s, (layout.MapRect.X - 8.0F * s) - (hx + 64.0F * s)),
                                       palette.TextSoft, tr.PinColor);
                    canvas.ButtonGlyph(B::B, hx + 16.0F * s, hy + 34.0F * s, 24.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 36.0F * s,
                                       hy + 34.0F * s, maxLeftTxt, palette.TextSoft, tr.Close);
                } else if (!shared.Snapshot.KinstaMapActive) {
                    canvas.ButtonGlyph(menu.ZoomInGlyph, hx + 16.0F * s, hy, 24.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 36.0F * s, hy,
                                       maxLeftTxt, palette.TextSoft, tr.ZoomIn);
                    canvas.ButtonGlyph(menu.ZoomOutGlyph, hx + 16.0F * s, hy + 34.0F * s, 24.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 36.0F * s,
                                       hy + 34.0F * s, maxLeftTxt, palette.TextSoft, tr.ZoomOut);
                }
            }
            if (rightW >= 125.0F * s) {
                const float hx = rightX + 8.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 64.0F * s;
                const float maxRightTxt = std::max(40.0F * s, (panel.X + panel.W - 10.0F * s) - (hx + 32.0F * s));
                if (menu.KinstaTutorialOpened) {
                    canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy + 34.0F * s, 22.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s,
                                       hy + 34.0F * s, maxRightTxt, palette.Accent, tr.Maiamai);
                } else if (shared.Snapshot.PinMenuActive) {
                    canvas.ButtonGlyph(B::X, hx + 14.0F * s, hy, 22.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s, hy,
                                       maxRightTxt, palette.TextSoft, tr.PinDelete);
                    canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy + 34.0F * s, 22.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s,
                                       hy + 34.0F * s, maxRightTxt, palette.TextSoft, tr.EditPin);
                } else if (!shared.Snapshot.KinstaMapActive) {
                    if (shared.Snapshot.MapSwitchAvailable) {
                        const bool inLorule =
                            (shared.Snapshot.World == 1 || shared.Snapshot.World == 3 || shared.Snapshot.World == 5);
                        const std::string_view otherWorld = inLorule ? tr.Hyrule : tr.Lorule;
                        const uint32_t col =
                            shared.Snapshot.MapSwitchPeeking ? palette.Accent : palette.TextSoft;
                        canvas.ButtonGlyph(menu.ShieldGlyph, hx + 14.0F * s, hy - 34.0F * s, 24.0F * s);
                        DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 36.0F * s,
                                           hy - 34.0F * s,
                                           std::max(36.0F * s, (panel.X + panel.W - 10.0F * s) - (hx + 36.0F * s)),
                                           col, otherWorld);
                    }
                    canvas.ButtonGlyph(B::X, hx + 14.0F * s, hy, 22.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s, hy,
                                       maxRightTxt, palette.TextSoft, tr.PlacePin);
                    canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy + 34.0F * s, 22.0F * s);
                    DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s,
                                       hy + 34.0F * s, maxRightTxt, palette.TextSoft, tr.EditPin);
                }
            }
        } else {
            const float rightX = layout.MapRect.X + layout.MapRect.W + 14.0F * s;
            const float rightW = panel.X + panel.W - rightX - 14.0F * s;
            if (rightW >= 125.0F * s) {
                const float hx = rightX + 8.0F * s;
                const float hy = layout.MapRect.Y + layout.MapRect.H - 30.0F * s;
                const float maxRightTxt = std::max(40.0F * s, (panel.X + panel.W - 10.0F * s) - (hx + 32.0F * s));
                canvas.ButtonGlyph(B::A, hx + 14.0F * s, hy, 22.0F * s);
                DrawFittedLeftText(canvas, TitleOverlayFont::Text, 15.0F * s, 10.5F * s, hx + 32.0F * s, hy,
                                   maxRightTxt, palette.TextSoft, tr.SelectFloor);
            }
        }
        break;
    }

    // Recessed compact footer legend on Paused Menu pages (zero vertical waste on Map).
    if (layout.Footer.Valid()) {
        const auto& foot = layout.Footer;
        canvas.FillRect(foot, palette.WoodDark, 9.0F * s);
        canvas.StrokeRect(foot, palette.PanelEdgeSoft, 9.0F * s, 1.2F * s);
        const float cy = foot.Y + foot.H * 0.5F;
        float lx = foot.X + 22.0F * s;
        if (menu.Tab == AlbwMenuTab::Items) {
            if (shared.Snapshot.YUnlocked()) {
                canvas.ButtonGlyph(B::Y, lx, cy, 22.0F * s);
                canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s, palette.Text, tr.EquipY);
                const float yLblW = canvas.MeasureText(TitleOverlayFont::Text, 16.0F * s, tr.EquipY).W;
                lx += std::max(132.0F * s, 16.0F * s + yLblW + 34.0F * s);
            }
            if (shared.Snapshot.XUnlocked()) {
                canvas.ButtonGlyph(B::X, lx, cy, 22.0F * s, 1.0F);
                canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s,
                            palette.Text, tr.EquipX);
            }
        } else if (menu.Tab == AlbwMenuTab::System) {
            canvas.ButtonGlyph(B::A, lx, cy, 22.0F * s);
            canvas.Text(TitleOverlayFont::Text, 16.0F * s, lx + 16.0F * s, cy - 9.5F * s, palette.Text, tr.Confirm);
        }
    }
}

inline void FillStroke(StarboardCtr::TitleOverlayCanvas& canvas, float ax, float ay, float bx, float by,
                       float thickness, uint32_t colour) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float length = std::hypot(dx, dy);
    if (length <= 0.0F) {
        return;
    }
    const float nx = -dy / length * thickness * 0.5F;
    const float ny = dx / length * thickness * 0.5F;
    canvas.FillTriangle(ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, colour);
    canvas.FillTriangle(ax + nx, ay + ny, bx - nx, by - ny, ax - nx, ay - ny, colour);
}

inline void StrokeRingExcept(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                             uint32_t colour, float thickness, float skipAngle, float skipHalf) {
    constexpr float kTwoPi = 6.28318530718F;
    const float span = kTwoPi - 2.0F * skipHalf;
    if (span <= 0.0F) {
        return;
    }
    const int steps = std::max(8, static_cast<int>(std::ceil(span * 16.0F)));
    const float start = skipAngle + skipHalf;
    float px = cx + std::cos(start) * radius;
    float py = cy + std::sin(start) * radius;
    for (int i = 1; i <= steps; ++i) {
        const float angle = start + span * static_cast<float>(i) / static_cast<float>(steps);
        const float x = cx + std::cos(angle) * radius;
        const float y = cy + std::sin(angle) * radius;
        FillStroke(canvas, px, py, x, y, thickness, colour);
        px = x;
        py = y;
    }
}

inline void DrawMinimapEdgePins(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMapView& view,
                                const AlbwMinimapSource& source, float cx, float cy, float radius, float s) {
    const float half = 0.5F * (source.Right - source.Left);
    if (half <= 0.0F) {
        return;
    }
    for (size_t i = 0U; i < view.MarkCount; ++i) {
        const AlbwMapView::Mark& mark = view.Marks[i];
        if (mark.Kind != AlbwMapMarkKind::Pin) {
            continue;
        }
        const AlbwMinimapMark placed = AlbwPlaceMinimapMark(view, source, mark);
        if (!placed.OnEdge) {
            continue;
        }
        const float nx = (view.CentreX() + mark.X * view.Zoom() - 0.5F * (source.Left + source.Right)) / half;
        const float ny = (view.CentreY() + mark.Y * view.Zoom() - 0.5F * (source.Top + source.Bottom)) / half;
        const float alpha = std::clamp((std::hypot(nx, ny) - kAlbwMinimapEdgeFrom) / 0.2F, 0.0F, 1.0F);
        const float x = cx + placed.X * radius;
        const float y = cy + placed.Y * radius;
        canvas.FillCircle(x, y, 8.6F * s, Fade(Rgba(18, 42, 29, 255), alpha));
        canvas.FillCircle(x, y, 7.0F * s, Fade(Rgba(255, 255, 255, 255), alpha));
        canvas.FillCircle(x, y, 5.2F * s, Fade(Rgba(226, 44, 36, 255), alpha));
        canvas.FillCircle(x - 1.6F * s, y - 1.8F * s, 1.6F * s, Fade(Rgba(255, 190, 180, 255), alpha));
    }
}

inline void FillMinimapOutOfBoundsMask(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy,
                                       float radius, float innerL, float innerT, float innerR, float innerB,
                                       bool lorule, bool dungeon, float s) {
    const float cTop = cy - radius;
    const float cBot = cy + radius;
    const float cLeft = cx - radius;
    const float cRight = cx + radius;
    if (innerL <= cLeft && innerR >= cRight && innerT <= cTop && innerB >= cBot) {
        return;
    }
    // Clean Zelda parchment/chart backdrop for uncharted margins beyond the
    // overworld or dungeon map border so Link stays dead-centred everywhere.
    const uint32_t fillCol = dungeon ? Rgba(26, 30, 38, 255)
                                     : (lorule ? Rgba(64, 54, 84, 255) : Rgba(188, 165, 122, 255));
    const uint32_t gridCol = dungeon ? Rgba(46, 54, 68, 115)
                                     : (lorule ? Rgba(90, 78, 114, 110) : Rgba(158, 134, 92, 110));
    const uint32_t edgeCol = dungeon ? Rgba(136, 116, 78, 225)
                                     : (lorule ? Rgba(148, 126, 178, 220) : Rgba(128, 98, 56, 225));

    auto chordHalf = [&](float y) noexcept -> float {
        const float dy = y - cy;
        const float r2 = radius * radius - dy * dy;
        return r2 > 0.0F ? std::sqrt(r2) : 0.0F;
    };
    auto fillTrap = [&](float x0L, float x0R, float y0, float x1L, float x1R, float y1, uint32_t col) {
        if ((x0R <= x0L && x1R <= x1L) || y1 <= y0) {
            return;
        }
        canvas.FillTriangle(x0L, y0, x0R, y0, x1R, y1, col);
        canvas.FillTriangle(x0L, y0, x1R, y1, x1L, y1, col);
    };

    constexpr int kSteps = 44;
    std::array<float, kSteps + 4> ys{};
    size_t yCount = 0U;
    for (int i = 0; i <= kSteps; ++i) {
        ys[yCount++] = cTop + (cBot - cTop) * (static_cast<float>(i) / static_cast<float>(kSteps));
    }
    if (innerT > cTop + 0.5F && innerT < cBot - 0.5F) ys[yCount++] = innerT;
    if (innerB > cTop + 0.5F && innerB < cBot - 0.5F) ys[yCount++] = innerB;
    std::sort(ys.begin(), ys.begin() + static_cast<std::ptrdiff_t>(yCount));

    for (size_t i = 0U; i + 1U < yCount; ++i) {
        const float y0 = ys[i];
        const float y1 = ys[i + 1U];
        if (y1 - y0 <= 1.0e-3F) continue;
        const float hw0 = chordHalf(y0);
        const float hw1 = chordHalf(y1);
        const float l0 = cx - hw0, r0 = cx + hw0;
        const float l1 = cx - hw1, r1 = cx + hw1;
        const float yMid = 0.5F * (y0 + y1);
        if (yMid < innerT || yMid > innerB) {
            fillTrap(l0, r0, y0, l1, r1, y1, fillCol);
        } else {
            if (innerL > l0 || innerL > l1) {
                fillTrap(l0, std::clamp(innerL, l0, r0), y0, l1, std::clamp(innerL, l1, r1), y1, fillCol);
            }
            if (innerR < r0 || innerR < r1) {
                fillTrap(std::clamp(innerR, l0, r0), r0, y0, std::clamp(innerR, l1, r1), r1, y1, fillCol);
            }
        }
    }

    // Subtle cartography grid lines inside the out-of-bounds parchment margin.
    const float gridStep = 22.0F * s;
    const float gridThick = std::max(1.0F, 1.1F * s);
    for (float gy = cTop + gridStep * 0.5F; gy < cBot; gy += gridStep) {
        const float hw = chordHalf(gy);
        const float gl = cx - hw, gr = cx + hw;
        if (gy < innerT || gy > innerB) {
            FillStroke(canvas, gl, gy, gr, gy, gridThick, gridCol);
        } else {
            if (innerL > gl + 2.0F) FillStroke(canvas, gl, gy, std::min(gr, innerL), gy, gridThick, gridCol);
            if (innerR < gr - 2.0F) FillStroke(canvas, std::max(gl, innerR), gy, gr, gy, gridThick, gridCol);
        }
    }
    for (float gx = cLeft + gridStep * 0.5F; gx < cRight; gx += gridStep) {
        const float dx = gx - cx;
        const float v2 = radius * radius - dx * dx;
        if (v2 <= 0.0F) continue;
        const float vh = std::sqrt(v2);
        const float gt = cy - vh, gb = cy + vh;
        if (gx < innerL || gx > innerR) {
            FillStroke(canvas, gx, gt, gx, gb, gridThick, gridCol);
        } else {
            if (innerT > gt + 2.0F) FillStroke(canvas, gx, gt, gx, std::min(gb, innerT), gridThick, gridCol);
            if (innerB < gb - 2.0F) FillStroke(canvas, gx, std::max(gt, innerB), gx, gb, gridThick, gridCol);
        }
    }

    // Crisp antique chart border along each visible map edge inside the circle.
    const float edgeThick = std::max(1.5F, 1.8F * s);
    if (innerT > cTop && innerT < cBot) {
        const float hw = chordHalf(innerT);
        const float xA = std::max(cx - hw, innerL);
        const float xB = std::min(cx + hw, innerR);
        if (xB > xA) FillStroke(canvas, xA, innerT, xB, innerT, edgeThick, edgeCol);
    }
    if (innerB > cTop && innerB < cBot) {
        const float hw = chordHalf(innerB);
        const float xA = std::max(cx - hw, innerL);
        const float xB = std::min(cx + hw, innerR);
        if (xB > xA) FillStroke(canvas, xA, innerB, xB, innerB, edgeThick, edgeCol);
    }
    if (innerL > cLeft && innerL < cRight) {
        const float dx = innerL - cx;
        const float vh = std::sqrt(std::max(0.0F, radius * radius - dx * dx));
        const float yA = std::max(cy - vh, innerT);
        const float yB = std::min(cy + vh, innerB);
        if (yB > yA) FillStroke(canvas, innerL, yA, innerL, yB, edgeThick, edgeCol);
    }
    if (innerR > cLeft && innerR < cRight) {
        const float dx = innerR - cx;
        const float vh = std::sqrt(std::max(0.0F, radius * radius - dx * dx));
        const float yA = std::max(cy - vh, innerT);
        const float yB = std::min(cy + vh, innerB);
        if (yB > yA) FillStroke(canvas, innerR, yA, innerR, yB, edgeThick, edgeCol);
    }
}

struct AlbwRingSkipArc {
    float Angle = 0.0F;
    float Half = 0.0F;
};

inline void StrokeRingExceptMany(StarboardCtr::TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                                 uint32_t colour, float thickness, std::span<const AlbwRingSkipArc> skips) {
    constexpr float kTwoPi = 6.28318530718F;
    constexpr int kSteps = 96;
    const auto skipped = [&](float angle) noexcept -> bool {
        for (const AlbwRingSkipArc& arc : skips) {
            if (arc.Half > 0.0F && std::fabs(std::remainder(angle - arc.Angle, kTwoPi)) < arc.Half) {
                return true;
            }
        }
        return false;
    };
    for (int i = 0; i < kSteps; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kSteps);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kSteps);
        const float mid = 0.5F * (a0 + a1);
        if (skipped(mid)) {
            continue;
        }
        FillStroke(canvas, cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                   cx + std::cos(a1) * radius, cy + std::sin(a1) * radius, thickness, colour);
    }
}

inline void DrawMinimapWhole(StarboardCtr::TitleOverlayCanvas& canvas, AlbwMenuShared& shared, bool /*withLens*/,
                             double seconds = 0.0) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const StarboardCtr::TitleOverlayRect square = AlbwComputeMenuLayout(width, height, snapshot.World).Minimap;
    const float diameter = square.W;
    const float x = square.X;
    const float y = square.Y;
    const AlbwMapPlacement placement = AlbwMapPlacementFor(snapshot.World);
    const AlbwMapView& view = shared.Menu.MapView;
    const AlbwMapPoint player = AlbwPlayerOnMap(shared.Menu, snapshot);
    const bool useExactPane =
        snapshot.MapPaneValid && AlbwIsOverworld(snapshot.World) && snapshot.PlayerValid &&
        std::isfinite(snapshot.PosX) && std::isfinite(snapshot.PosZ);
    const bool useExactDungeon =
        AlbwIsDungeon(snapshot.World) && snapshot.DungeonPlayerValid && snapshot.PlayerValid &&
        std::isfinite(snapshot.DungeonPlayerX) && std::isfinite(snapshot.DungeonPlayerY);
    const bool useExactLock = useExactPane || useExactDungeon;
    AlbwMinimapSource source = AlbwMinimapSourceForSnapshot(shared.Menu, snapshot, 42.0F);
    AlbwRenderedMapPane renderedPane = AlbwResolveRenderedMapPane(view, snapshot);
    // Guard against 1-frame overworld area-border discontinuities ONLY when the
    // live rendered lower-screen quad (`view.Seen`) is absent (e.g. blank lower
    // frame). When `view.Seen` is true and exact pane tracking is active,
    // `AlbwResolveRenderedMapPane` already matches the exact lower-screen
    // texture rendered on this frame -- holding a stale pre-zoom crop for 3
    // frames would sample the wrong region of the newly zoomed texture.
    const bool activeZoomTransition =
        view.IsZoomTransition() || snapshot.MapZoomState == 1U || snapshot.MapZoomState == 3U ||
        (useExactPane && view.Seen);
    if (shared.Menu.SmoothSourceValid && shared.Menu.SmoothSourceWorld == snapshot.World &&
        !activeZoomTransition) {
        const float prevSpan = shared.Menu.SmoothSource.Right - shared.Menu.SmoothSource.Left;
        const float nextSpan = source.Right - source.Left;
        const float prevCx = 0.5F * (shared.Menu.SmoothSource.Left + shared.Menu.SmoothSource.Right);
        const float prevCy = 0.5F * (shared.Menu.SmoothSource.Top + shared.Menu.SmoothSource.Bottom);
        const float nextCx = 0.5F * (source.Left + source.Right);
        const float nextCy = 0.5F * (source.Top + source.Bottom);
        const float jump = std::hypot(nextCx - prevCx, nextCy - prevCy);
        const bool paneJump =
            shared.Menu.SmoothPaneValid &&
            (std::hypot(renderedPane.OriginX - shared.Menu.SmoothPaneOriginX,
                        renderedPane.OriginY - shared.Menu.SmoothPaneOriginY) > 24.0F ||
             std::fabs(renderedPane.ScaleX - shared.Menu.SmoothPaneScaleX) > 0.20F ||
             std::fabs(renderedPane.ScaleY - shared.Menu.SmoothPaneScaleY) > 0.20F);
        if ((jump > 36.0F || std::fabs(nextSpan - prevSpan) > 18.0F || paneJump) &&
            shared.Menu.SmoothSourceJumpHold < 3U) {
            source = shared.Menu.SmoothSource;
            if (shared.Menu.SmoothPaneValid) {
                renderedPane.OriginX = shared.Menu.SmoothPaneOriginX;
                renderedPane.OriginY = shared.Menu.SmoothPaneOriginY;
                renderedPane.ScaleX = shared.Menu.SmoothPaneScaleX;
                renderedPane.ScaleY = shared.Menu.SmoothPaneScaleY;
            }
            ++shared.Menu.SmoothSourceJumpHold;
        } else {
            shared.Menu.SmoothSourceJumpHold = 0U;
        }
    } else {
        shared.Menu.SmoothSourceJumpHold = 0U;
    }
    // When exact FieldMap->mapPane coordinates are available, lock centreAlpha=1.0
    // so Link stays dead-centred on every single frame zoomed out, mid-zoom, and
    // zoomed in (zero drift or lag); only damp fallback probe-based crops.
    if (!useExactLock && shared.Menu.SmoothSourceValid && shared.Menu.SmoothSourceJumpHold == 0U) {
        const float prevSpan = shared.Menu.SmoothSource.Right - shared.Menu.SmoothSource.Left;
        const float nextSpan = source.Right - source.Left;
        const float prevCx = 0.5F * (shared.Menu.SmoothSource.Left + shared.Menu.SmoothSource.Right);
        const float prevCy = 0.5F * (shared.Menu.SmoothSource.Top + shared.Menu.SmoothSource.Bottom);
        const float nextCx = 0.5F * (source.Left + source.Right);
        const float nextCy = 0.5F * (source.Top + source.Bottom);
        const float jump = std::hypot(nextCx - prevCx, nextCy - prevCy);
        const bool zooming = view.IsZoomTransition() || std::fabs(nextSpan - prevSpan) > 0.75F;
        if (zooming || jump < 48.0F) {
            const float spanAlpha = zooming ? 0.28F : 0.36F;
            const float centreAlpha = zooming ? 1.0F : 0.45F;
            const float smoothSpan = prevSpan + (nextSpan - prevSpan) * spanAlpha;
            const float smoothCx = prevCx + (nextCx - prevCx) * centreAlpha;
            const float smoothCy = prevCy + (nextCy - prevCy) * centreAlpha;
            if (player.Known) {
                const float clampedCx =
                    std::clamp(smoothCx, static_cast<float>(placement.Left), static_cast<float>(placement.Right));
                const float clampedCy =
                    std::clamp(smoothCy, static_cast<float>(placement.Top), static_cast<float>(placement.Bottom));
                source.Left = clampedCx - smoothSpan * 0.5F;
                source.Top = clampedCy - smoothSpan * 0.5F;
            } else {
                const float minLeft = static_cast<float>(placement.Left);
                const float maxLeft = std::max(minLeft, static_cast<float>(placement.Right) - smoothSpan);
                const float minTop = static_cast<float>(placement.Top);
                const float maxTop = std::max(minTop, static_cast<float>(placement.Bottom) - smoothSpan);
                source.Left = std::clamp(smoothCx - smoothSpan * 0.5F, minLeft, maxLeft);
                source.Top = std::clamp(smoothCy - smoothSpan * 0.5F, minTop, maxTop);
            }
            source.Right = source.Left + smoothSpan;
            source.Bottom = source.Top + smoothSpan;
        }
    }
    shared.Menu.SmoothSource = source;
    shared.Menu.SmoothPaneOriginX = renderedPane.OriginX;
    shared.Menu.SmoothPaneOriginY = renderedPane.OriginY;
    shared.Menu.SmoothPaneScaleX = renderedPane.ScaleX;
    shared.Menu.SmoothPaneScaleY = renderedPane.ScaleY;
    shared.Menu.SmoothPaneValid = true;
    shared.Menu.SmoothSourceWorld = snapshot.World;
    shared.Menu.SmoothSourceValid = true;

    StarboardCtr::TitleOverlayScreenRegion region;
    region.Target = {x, y, diameter, diameter};
    region.SourceLeft = source.Left;
    region.SourceTop = source.Top;
    region.SourceRight = source.Right;
    region.SourceBottom = source.Bottom;
    region.Round = true;
    canvas.ScreenRegion(region);
    const float radius = diameter * 0.5F;
    const float cx = x + radius;
    const float cy = y + radius;
    const float span = source.Right - source.Left;
    if ((useExactLock || player.Known) && span > 0.0F) {
        float validLeft = static_cast<float>(placement.Left);
        float validTop = static_cast<float>(placement.Top);
        float validRight = static_cast<float>(placement.Right);
        float validBottom = static_cast<float>(placement.Bottom);
        if (useExactPane) {
            const float relScaleX = renderedPane.ScaleX / kAlbwMapZoomOutScale;
            const float relScaleY = renderedPane.ScaleY / kAlbwMapZoomOutScale;
            validLeft = std::max(validLeft, renderedPane.OriginX +
                                                (static_cast<float>(placement.Left) - 145.0F) * relScaleX);
            validTop = std::max(validTop, renderedPane.OriginY +
                                              (static_cast<float>(placement.Top) - 104.0F) * relScaleY);
            validRight = std::min(validRight, renderedPane.OriginX +
                                                  (static_cast<float>(placement.Right) - 145.0F) * relScaleX);
            validBottom = std::min(validBottom, renderedPane.OriginY +
                                                    (static_cast<float>(placement.Bottom) - 104.0F) * relScaleY);
        } else if (view.Seen && !AlbwIsDungeon(snapshot.World)) {
            validLeft = std::max(validLeft, view.X(static_cast<float>(placement.Left)));
            validTop = std::max(validTop, view.Y(static_cast<float>(placement.Top)));
            validRight = std::min(validRight, view.X(static_cast<float>(placement.Right)));
            validBottom = std::min(validBottom, view.Y(static_cast<float>(placement.Bottom)));
        }
        const float innerL = x + (validLeft - source.Left) / span * diameter;
        const float innerT = y + (validTop - source.Top) / span * diameter;
        const float innerR = x + (validRight - source.Left) / span * diameter;
        const float innerB = y + (validBottom - source.Top) / span * diameter;
        FillMinimapOutOfBoundsMask(canvas, cx, cy, radius, innerL, innerT, innerR, innerB,
                                   snapshot.World == 1, AlbwIsDungeon(snapshot.World), s);
    }

    // Objective rim markers (supports up to 8 simultaneous objectives, both
    // zoomed out AND zoomed in, outdoors only): draw the authentic pulsing
    // DestinationIcon crimson X cleanly right on the minimap rim with no
    // backing circle and no ring cutout.
    struct PlacedObjectiveBadge {
        float Bx = 0.0F;
        float By = 0.0F;
    };
    std::array<PlacedObjectiveBadge, kAlbwMaxObjectives> badges{};
    size_t badgeCount = 0U;
    if ((useExactPane || player.Known) && AlbwIsOverworld(snapshot.World) && span > 0.0F) {
        struct ObjCandidate {
            float X = 0.0F;
            float Y = 0.0F;
        };
        std::array<ObjCandidate, kAlbwMaxObjectives> candidates{};
        size_t candidateCount = 0U;
        const auto addCandidate = [&](float ox, float oy) noexcept {
            for (size_t i = 0U; i < candidateCount; ++i) {
                if (std::hypot(ox - candidates[i].X, oy - candidates[i].Y) <= 6.0F) {
                    return;
                }
            }
            if (candidateCount < kAlbwMaxObjectives) {
                candidates[candidateCount++] = {ox, oy};
            }
        };
        if (snapshot.GuestObjectivesValid) {
            for (size_t i = 0U; i < snapshot.GuestObjectiveCount && i < kAlbwMaxObjectives; ++i) {
                const float relX = kAlbwMapWorldToPanScale * snapshot.GuestObjectives[i].WorldX * kAlbwMapZoomOutScale;
                const float relY = kAlbwMapWorldToPanScale * snapshot.GuestObjectives[i].WorldZ * kAlbwMapZoomOutScale;
                addCandidate(relX, relY);
            }
        } else {
            if (!view.IsZoomTransition()) {
                for (size_t i = 0U; i < view.MarkCount; ++i) {
                    if (view.Marks[i].Kind == AlbwMapMarkKind::Objective) {
                        addCandidate(view.Marks[i].X, view.Marks[i].Y);
                    }
                }
            }
            for (size_t i = 0U; i < shared.Menu.ObjectiveCount && i < kAlbwMaxObjectives; ++i) {
                if (shared.Menu.Objectives[i].Known) {
                    addCandidate(shared.Menu.Objectives[i].X, shared.Menu.Objectives[i].Y);
                }
            }
            if (candidateCount == 0U && shared.Menu.Objective.Known) {
                addCandidate(shared.Menu.Objective.X, shared.Menu.Objective.Y);
            }
        }

        const float half = 0.5F * span;
        const float relScaleX = useExactPane ? (renderedPane.ScaleX / kAlbwMapZoomOutScale) : view.Zoom();
        const float relScaleY = useExactPane ? (renderedPane.ScaleY / kAlbwMapZoomOutScale) : view.Zoom();
        const float originX = useExactPane ? renderedPane.OriginX : view.CentreX();
        const float originY = useExactPane ? renderedPane.OriginY : view.CentreY();
        for (size_t i = 0U; i < candidateCount && badgeCount < kAlbwMaxObjectives; ++i) {
            const float ox = originX + candidates[i].X * relScaleX;
            const float oy = originY + candidates[i].Y * relScaleY;
            const float nx = (ox - 0.5F * (source.Left + source.Right)) / half;
            const float ny = (oy - 0.5F * (source.Top + source.Bottom)) / half;
            const float distance = std::hypot(nx, ny);
            // Only place a rim indicator once the objective lies past the
            // circular aperture edge so it never overlaps the map's own red X.
            if (distance <= 1.02F) {
                continue;
            }
            const float placed = std::min(distance, 1.0F);
            const float lx = distance > 0.0F ? nx / distance * placed : 0.0F;
            const float ly = distance > 0.0F ? ny / distance * placed : 0.0F;
            constexpr float kTwoPi = 6.28318530718F;
            constexpr float kMinusAngle = 0.78539816339F; // atan2(0.72, 0.72) = +45 deg
            constexpr float kMinusClearanceRad = 0.38F;   // full clearance around (-) badge
            constexpr float kObjPairMinSepRad = 0.24F;
            float angle = std::atan2(ly, lx);
            const float delta = std::remainder(angle - kMinusAngle, kTwoPi);
            if (std::fabs(delta) < kMinusClearanceRad) {
                angle = kMinusAngle + (delta >= 0.0F ? kMinusClearanceRad : -kMinusClearanceRad);
            }
            for (size_t prev = 0U; prev < badgeCount; ++prev) {
                const float prevAngle = std::atan2(badges[prev].By - cy, badges[prev].Bx - cx);
                const float sep = std::remainder(angle - prevAngle, kTwoPi);
                if (std::fabs(sep) < kObjPairMinSepRad) {
                    const float awaySign = (std::remainder(angle - kMinusAngle, kTwoPi) >= 0.0F) ? 1.0F : -1.0F;
                    angle += awaySign * kObjPairMinSepRad;
                }
            }
            badges[badgeCount++] = {cx + std::cos(angle) * radius, cy + std::sin(angle) * radius};
        }
    }

    canvas.StrokeCircle(cx, cy, radius + 2.0F * s, Rgba(4, 10, 7, 155), 6.0F * s);
    canvas.StrokeCircle(cx, cy, radius, Rgba(230, 198, 106, 240), 3.0F * s);
    canvas.StrokeCircle(cx, cy, radius - 2.0F * s, Rgba(248, 244, 224, 110), 1.0F * s);

    canvas.FillCircle(cx, cy - radius, 5.5F * s, Rgba(18, 42, 29, 245));
    canvas.StrokeCircle(cx, cy - radius, 5.5F * s, Rgba(236, 204, 108, 245), 1.8F * s);
    canvas.FillCircle(cx, cy - radius, 2.2F * s, Rgba(248, 224, 128, 255));
    if ((useExactPane || player.Known) && AlbwIsOverworld(snapshot.World)) {
        DrawMinimapEdgePins(canvas, view, source, cx, cy, radius, s);
    }
    const float pulse = 0.5F + 0.5F * static_cast<float>(std::sin(seconds * 5.2));
    const float xPulseScale = 0.94F + 0.10F * pulse;
    const AlbwIconAtlas& atlas = IconAtlas();
    const auto drawAuthenticX = [&](float xPos, float yPos, float iconSz, float fallbackArm) {
        if (DrawIcon(canvas, "DestinationIcon", xPos, yPos, iconSz)) {
            return;
        }
        // Never flash crude vector Xs on initial save load while the async
        // DestinationIcon atlas is warming or already uploaded; keep the
        // fallback only when no RomFS atlas is loading (host unit tests).
        if (IsMenuAssetWarmInFlight() || atlas.Texture != 0U) {
            return;
        }
        FillStroke(canvas, xPos - fallbackArm, yPos - fallbackArm, xPos + fallbackArm, yPos + fallbackArm,
                   6.0F * s, Rgba(255, 255, 255, 255));
        FillStroke(canvas, xPos - fallbackArm, yPos + fallbackArm, xPos + fallbackArm, yPos - fallbackArm,
                   6.0F * s, Rgba(255, 255, 255, 255));
        FillStroke(canvas, xPos - fallbackArm, yPos - fallbackArm, xPos + fallbackArm, yPos + fallbackArm,
                   3.2F * s, Rgba(226, 38, 32, 255));
        FillStroke(canvas, xPos - fallbackArm, yPos + fallbackArm, xPos + fallbackArm, yPos - fallbackArm,
                   3.2F * s, Rgba(226, 38, 32, 255));
    };
    for (size_t i = 0U; i < badgeCount; ++i) {
        drawAuthenticX(badges[i].Bx, badges[i].By, 23.0F * s * xPulseScale, 7.2F * s * xPulseScale);
    }
    // Subtle (-) button badge tucked at the bottom-right rim of the corner
    // minimap so players immediately see how to open the full map. Always draw
    // through FlightCanvas as well so it scales and fades smoothly with the rim.
    {
        const float badgeX = cx + radius * 0.72F;
        const float badgeY = cy + radius * 0.72F;
        canvas.FillCircle(badgeX, badgeY, 13.5F * s, Rgba(18, 42, 29, 238));
        canvas.StrokeCircle(badgeX, badgeY, 13.5F * s, Rgba(230, 198, 106, 235), 1.8F * s);
        canvas.ButtonGlyph(StarboardCtr::TitleOverlayButton::Minus, badgeX, badgeY, 18.0F * s);
    }
}

void DrawMinimap(StarboardCtr::TitleOverlayCanvas& canvas, AlbwMenuShared& shared, double seconds) {
    if (shared.Menu.MinimapReenterGuard) {
        if (shared.Menu.MinimapReenterFrames < 3U) {
            return;
        }
        shared.Menu.MinimapReenterGuard = false;
    }
    const float rise =
        static_cast<float>(std::clamp((seconds - shared.Menu.MinimapUpAt) / kAlbwMinimapFadeSeconds, 0.0, 1.0));
    if (rise >= 1.0F) {
        DrawMinimapWhole(canvas, shared, true, seconds);
        return;
    }
    const float eased = 1.0F - (1.0F - rise) * (1.0F - rise);
    const StarboardCtr::TitleOverlayRect square =
        AlbwComputeMenuLayout(canvas.Width(), canvas.Height(), shared.Snapshot.World).Minimap;
    const float scale = 0.55F + 0.45F * eased;
    FlightCanvas small(canvas, scale, (square.X + 0.5F * square.W) * (1.0F - scale),
                       (square.Y + 0.5F * square.H) * (1.0F - scale), eased, true);
    DrawMinimapWhole(small, shared, false, seconds);
}

// Smooth independent 4-component flight morph between the 1:1 corner minimap
// and the maximized MapRect with zero aspect jump or map-edge artifacts.
void DrawMenuFlight(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared, double seconds,
                    float amount) {
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, snapshot.World, AlbwMenuTab::Map);
    const float e = amount * amount * (3.0F - 2.0F * amount);
    const AlbwMinimapSource from = AlbwMinimapSourceForSnapshot(shared.Menu, snapshot, 42.0F);
    const auto mix = [e](float a, float b) noexcept { return a + (b - a) * e; };
    const StarboardCtr::TitleOverlayRect mapTarget{
        mix(layout.Minimap.X, layout.MapRect.X),
        mix(layout.Minimap.Y, layout.MapRect.Y),
        mix(layout.Minimap.W, layout.MapRect.W),
        mix(layout.Minimap.H, layout.MapRect.H),
    };
    const float scale = mapTarget.H / layout.MapRect.H;
    const float targetCx = mapTarget.X + mapTarget.W * 0.5F;
    const float targetCy = mapTarget.Y + mapTarget.H * 0.5F;
    const float mapCx = layout.MapRect.X + layout.MapRect.W * 0.5F;
    const float mapCy = layout.MapRect.Y + layout.MapRect.H * 0.5F;
    const float offsetX = targetCx - mapCx * scale;
    const float offsetY = targetCy - mapCy * scale;
    AlbwMapCrop crop;
    crop.Left = mix(from.Left, layout.MapCrop.Left);
    crop.Top = mix(from.Top, layout.MapCrop.Top);
    crop.Right = mix(from.Right, layout.MapCrop.Right);
    crop.Bottom = mix(from.Bottom, layout.MapCrop.Bottom);
    const float chromeAlpha = std::clamp((e - 0.12F) / 0.55F, 0.0F, 1.0F);
    FlightCanvas flight(canvas, scale, offsetX, offsetY, chromeAlpha, e < 0.15F, &mapTarget);
    DrawMenu(flight, shared, seconds, &crop, 4.0F);

    const float s = height / 720.0F;
    const float radius = mapTarget.H * 0.5F;
    const float rimT = std::clamp(1.0F - e / 0.14F, 0.0F, 1.0F);
    const float rim = rimT * rimT;
    if (rim > 0.01F) {
        canvas.StrokeCircle(targetCx, targetCy, radius + 2.0F * s, Fade(Rgba(4, 10, 7, 155), rim), 6.0F * s);
        canvas.StrokeCircle(targetCx, targetCy, radius, Fade(Rgba(230, 198, 106, 240), rim), 3.0F * s);
    }
}

// Authentic game-style Dungeon Keys counter tucked cleanly right underneath
// Rupees at top-right: uses trimmed HD KeySmall_00 / KeyBoss_00 matched to the
// exact green Rupee height, and 4x MessageFont.bffnt digits processed with
// Gm_MainSystemBaseB::T_Rupee_00's exact A4 core-only ramp (pure bright white,
// single crisp pure-black drop shadow matching T_Rupee_00's (+1, +3) 3DS px
// offset, and flush right-edge alignment with T_Rupee_00).
void DrawDungeonKeysHud(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared) {
    using StarboardCtr::TitleOverlayFont;
    const AlbwGuestSnapshot& snapshot = shared.Snapshot;
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const bool hasSmall = snapshot.SmallKeys > 0U;
    const bool hasBoss = snapshot.HasBossKey;
    if (!hasSmall && !hasBoss) {
        return;
    }
    EnsureIconAtlas(snapshot.Region, false);
    const AlbwIconAtlas& atlas = IconAtlas();

    // Match lifted II_Rupy_00 visual height (~34 px at 720p) and T_Rupee_00's
    // exact 1.95 px/3DS-px scale (18x24 cell -> 35.1x46.8 px, 12 px advance ->
    // 23.4 px, single black drop shadow at (+1.95, +5.85) px).
    constexpr float kRupeeScale = 1.95F;
    const float smallH = 34.0F * s;
    const float smallAspect =
        (atlas.KeySmallW > 0U && atlas.KeySmallH > 0U)
            ? static_cast<float>(atlas.KeySmallW) / static_cast<float>(atlas.KeySmallH)
            : 0.68F;
    const float smallW = std::round(smallH * smallAspect);

    const float bossH = 36.0F * s;
    const float bossAspect =
        (atlas.KeyBossW > 0U && atlas.KeyBossH > 0U)
            ? static_cast<float>(atlas.KeyBossW) / static_cast<float>(atlas.KeyBossH)
            : 0.78F;
    const float bossW = std::round(bossH * bossAspect);

    char numBuf[16] = {};
    size_t digitCount = 0U;
    const bool useRupeeStrip =
        atlas.RupeeDigitsTex != 0U && atlas.RupeeDigitCellW > 0U && atlas.RupeeDigitCellH > 0U;
    const float cellDrawW = 18.0F * kRupeeScale * s;
    const float cellDrawH = 24.0F * kRupeeScale * s;
    const float digitStep = 12.0F * kRupeeScale * s;
    const float fontSz = 36.0F * s;
    StarboardCtr::TitleOverlaySize numSize{};
    float digitsVisW = 0.0F;
    float firstDigitLeftPad = 0.0F;
    if (hasSmall) {
        const unsigned count = static_cast<unsigned>(std::min<uint8_t>(snapshot.SmallKeys, 99U));
        std::snprintf(numBuf, sizeof(numBuf), "%u", count);
        digitCount = std::strlen(numBuf);
        if (useRupeeStrip && digitCount > 0U) {
            const uint32_t firstD = static_cast<uint32_t>(numBuf[0] - '0');
            const uint32_t lastD = static_cast<uint32_t>(numBuf[digitCount - 1U] - '0');
            firstDigitLeftPad = (firstD < 10U ? atlas.RupeeDigitLeftFrac[firstD] : 0.22F) * cellDrawW;
            const float lastRight =
                (lastD < 10U ? atlas.RupeeDigitRightFrac[lastD] : 0.72F) * cellDrawW;
            digitsVisW = std::max(1.0F, static_cast<float>(digitCount - 1U) * digitStep + lastRight - firstDigitLeftPad);
        } else {
            numSize = canvas.MeasureText(TitleOverlayFont::GameText, fontSz, numBuf);
            if (numSize.W <= 0.0F) numSize.W = 20.0F * s;
            if (numSize.H <= 0.0F) numSize.H = 28.0F * s;
            digitsVisW = numSize.W;
        }
    }

    // Visual gap between the key icon and the first visible digit stroke matches
    // the ~9-11 px gap between the green Rupee icon and T_Rupee_00 digits.
    const float iconGap = 9.0F * s;
    const float bossGap = 14.0F * s;
    float totalW = 0.0F;
    if (hasBoss) {
        totalW += bossW;
    }
    if (hasBoss && hasSmall) {
        totalW += bossGap;
    }
    if (hasSmall) {
        totalW += smallW + iconGap + digitsVisW;
    }

    // Matches T_Rupee_00 exact right visible edge (1224 px at 720p = width - 56 * s)
    // and sits cleanly beneath Rupees (y = 128..162 at 720p).
    const float rightEdge = width - 56.0F * s;
    float curX = std::round(rightEdge - totalW);
    const float cy = std::round(186.0F * s);
    const float shadowDx = 1.0F * kRupeeScale * s;
    const float shadowDy = 2.6F * kRupeeScale * s;
    const uint32_t shadowCol = Rgba(0, 0, 0, 185);

    const auto drawShadowedKey = [&](uint32_t tex, float x, float y, float w, float h, uint32_t fallbackCol) {
        const StarboardCtr::TitleOverlayRect dst{std::round(x), std::round(y), std::round(w), std::round(h)};
        if (tex != 0U) {
            canvas.Image(tex, {dst.X + shadowDx, dst.Y + shadowDy * 0.65F, dst.W, dst.H}, 0.0F, 0.0F, 1.0F, 1.0F,
                         shadowCol);
            canvas.Image(tex, dst, 0.0F, 0.0F, 1.0F, 1.0F, Rgba(255, 255, 255, 255));
        } else {
            canvas.FillCircle(dst.X + dst.W * 0.5F, dst.Y + dst.H * 0.5F, 8.0F * s, fallbackCol);
        }
    };

    if (hasBoss) {
        drawShadowedKey(atlas.KeyBossTex, curX, cy - bossH * 0.5F, bossW, bossH, Rgba(240, 186, 48, 255));
        curX += bossW + (hasSmall ? bossGap : 0.0F);
    }
    if (hasSmall) {
        drawShadowedKey(atlas.KeySmallTex, curX, cy - smallH * 0.5F, smallW, smallH, Rgba(220, 226, 232, 255));
        curX += smallW + iconGap - firstDigitLeftPad;
        if (useRupeeStrip && digitCount > 0U) {
            // Visible digit core spans rows 6..18 out of 24 (center at row 12.5),
            // so cy - cellDrawH * 0.52 aligns digits dead-centre on the key icon.
            const float dy = std::round(cy - cellDrawH * 0.52F);
            const float padU = 2.0F / static_cast<float>(atlas.RupeeDigitCellW * 10U);
            const float padV = 2.0F / static_cast<float>(atlas.RupeeDigitCellH);
            const float cellU = 0.1F;
            for (size_t i = 0U; i < digitCount; ++i) {
                const int d = numBuf[i] - '0';
                if (d < 0 || d > 9) {
                    continue;
                }
                const float dx = std::round(curX + static_cast<float>(i) * digitStep);
                const float u0 = static_cast<float>(d) * cellU + padU;
                const float u1 = static_cast<float>(d + 1) * cellU - padU;
                const float v0 = padV;
                const float v1 = 1.0F - padV;
                canvas.Image(atlas.RupeeDigitsTex, {dx + shadowDx, dy + shadowDy, cellDrawW, cellDrawH},
                             u0, v0, u1, v1, shadowCol);
                canvas.Image(atlas.RupeeDigitsTex, {dx, dy, cellDrawW, cellDrawH},
                             u0, v0, u1, v1, Rgba(255, 255, 255, 255));
            }
        } else {
            const float tx = std::round(curX);
            const float ty = std::round(cy - numSize.H * 0.50F);
            canvas.Text(TitleOverlayFont::GameText, fontSz, tx + shadowDx, ty + shadowDy, shadowCol, numBuf);
            canvas.Text(TitleOverlayFont::GameText, fontSz, tx, ty, Rgba(255, 255, 255, 255), numBuf);
        }
    }
}

void DrawKinstaTutorialOverlay(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared,
                               double seconds) {
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwChromeLabels& tr = ActiveChromeLabels();
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    EnsureIconAtlas(shared.Snapshot.Region, false);

    if (shared.Snapshot.KinstaMapOpen) {
        // Non-blocking compact Maiamai Map preview card (exact 280:206 aspect)
        // tucked cleanly in the upper-left corner (where hearts/stamina hide
        // during dialogue, leaving top-right X/Y/Rupees and bottom-center
        // Mother Maiamai text 100% unobstructed).
        const float cardW = std::round(299.0F * s);
        const float cardH = std::round(220.0F * s);
        const StarboardCtr::TitleOverlayRect card{
            std::round(28.0F * s),
            std::round(26.0F * s),
            cardW,
            cardH,
        };
        const AlbwMapCrop kinstaCrop{
            static_cast<float>(kAlbwMapScrollLeft),
            static_cast<float>(kAlbwMapScrollTop),
            static_cast<float>(kAlbwMapScrollRight),
            static_cast<float>(kAlbwKinstaMapScrollBottom),
        };
        // ScreenRegion blits underneath the ImGui draw list, so frame the card
        // with outer strokes only (never FillRect over it) matching DrawMenu.
        DrawMapPicture(canvas, palette, card, kinstaCrop, s);
        return;
    }

    // Pulsing bottom-left prompt pill while Mother Maiamai waits for the player
    // to open the Map menu and trigger the Maiamai Map icon.
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, shared.Snapshot.World);
    const auto& pill = layout.KinstaPromptPill;
    const float pulse = 0.55F + 0.45F * static_cast<float>(std::sin(seconds * 5.2));
    canvas.FillRect({pill.X + 2.0F * s, pill.Y + 3.0F * s, pill.W, pill.H}, Rgba(4, 8, 6, 175), pill.H * 0.5F);
    canvas.FillRect(pill, palette.Panel, pill.H * 0.5F);
    canvas.StrokeRect(pill, Fade(palette.Accent, pulse), pill.H * 0.5F, 2.4F * s);
    const float cy = pill.Y + pill.H * 0.5F;
    float tx = pill.X + 22.0F * s;
    canvas.ButtonGlyph(B::Minus, tx, cy, 24.0F * s);
    tx += 20.0F * s;
    if (DrawIcon(canvas, "II_Kinsuta32_00", tx + 11.0F * s, cy, 24.0F * s)) {
        tx += 26.0F * s;
    }
    const float maxW = std::max(40.0F * s, (pill.X + pill.W - 14.0F * s) - tx);
    DrawFittedLeftText(canvas, StarboardCtr::TitleOverlayFont::Title, 19.0F * s, 12.0F * s,
                       tx, cy, maxW, palette.Accent, tr.Map);
}

void DrawCutsceneSkipOverlay(StarboardCtr::TitleOverlayCanvas& canvas, const AlbwMenuShared& shared,
                             double seconds) {
    namespace B = StarboardCtr::TitleOverlayButton;
    const MenuPalette palette{};
    const AlbwChromeLabels& tr = ActiveChromeLabels();
    const float width = canvas.Width();
    const float height = canvas.Height();
    const float s = height / 720.0F;
    const AlbwMenuLayout layout = AlbwComputeMenuLayout(width, height, shared.Snapshot.World);
    const auto& pill = layout.CutsceneSkipPill;
    const float pulse = 0.65F + 0.35F * static_cast<float>(std::sin(seconds * 4.5));
    canvas.FillRect({pill.X + 2.0F * s, pill.Y + 3.0F * s, pill.W, pill.H}, Rgba(4, 8, 6, 175), pill.H * 0.5F);
    canvas.FillRect(pill, palette.Panel, pill.H * 0.5F);
    canvas.StrokeRect(pill, Fade(palette.Accent, pulse), pill.H * 0.5F, 2.2F * s);
    const float cy = pill.Y + pill.H * 0.5F;
    const float gx = pill.X + 24.0F * s;
    canvas.ButtonGlyph(B::Plus, gx, cy, 24.0F * s);
    const float tx = gx + 20.0F * s;
    const float maxW = std::max(40.0F * s, (pill.X + pill.W - 14.0F * s) - tx);
    DrawFittedLeftText(canvas, StarboardCtr::TitleOverlayFont::Title, 19.0F * s, 11.5F * s,
                       tx, cy, maxW, palette.Text, tr.Skip);
}

} // namespace detail
} // namespace StarboardTitle
