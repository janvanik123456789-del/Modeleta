# Příkazy Modelety

Tuto stránku vytváří program (modeleta --write-commands-doc) a hlídá ji test commands.doc: neupravujte ji ručně.

Id příkazu se nikdy nemění. Druh říká, co spuštění udělá: pohled (mění jen to, co je vidět), změna (změní návrh hned), formulář (otevře formulář nebo nástroj a člověk pokračuje), uložení (zapíše soubor), dialog (ptá se v okně systému; asistent ho nikdy nespustí).

## Soubor

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `file.new` | Díl | Založí nový díl | Ctrl+N | změna |
| `file.open` | Otevřít... | Otevře díl, sestavu nebo soubor STEP, IGES či STL | Ctrl+O | dialog |
| `file.save` | Uložit | Uloží otevřený dokument | Ctrl+S | uložení |
| `edit.undo` | Zpět | Vezme zpět poslední změnu | Ctrl+Z | změna |
| `edit.redo` | Znovu | Provede znovu změnu, která byla vzata zpět | Ctrl+Y | změna |

## Zobrazení

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `view.fit_alt` | Zobrazit vše | Vejde vše do okna |  | pohled |
| `view.zoom_in` | Přiblížit | Přiblíží pohled |  | pohled |
| `view.zoom_out` | Oddálit | Oddálí pohled |  | pohled |
| `view.normal` | Kolmý pohled (potřebuje vybranou rovinu) | Podívá se kolmo na vybranou rovinu (zatím není) |  | pohled |
| `view.multiview` | Více pohledů | Ukáže díl ve více pohledech najednou (zatím není) |  | pohled |
| `view.hide_alt` | Skrýt nebo ukázat vybrané | Skryje nebo odkryje vybrané prvky |  | pohled |
| `view.hidden_alt` | Skryté prvky | Ukáže skryté prvky místo viditelných |  | pohled |

## Měření

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `measure.pick` | Měření | Změří vybrané plochy, hrany nebo body |  | formulář |
| `measure.section` | Analýza řezu | Ořízne pohled rovinou a změří průřez |  | formulář |
| `ai.chat` | AI | Otevře chat s AI |  | pohled |

## Zobrazení

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `view.fit` | Zobrazit vše | Vejde vše do okna |  | pohled |
| `view.appearance` | Vzhled | Nastaví průhlednost a barvu ploch, těles a dílů |  | formulář |
| `view.hide` | Skrýt nebo ukázat vybrané | Skryje nebo odkryje vybrané prvky |  | pohled |
| `view.hidden` | Skryté prvky | Ukáže skryté prvky místo viditelných |  | pohled |

## Souřadné systémy

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `axis.new` | Nový souřadný systém | Vytvoří souřadný systém v bodě, podle hran, os nebo ploch |  | formulář |
| `axis.show` | Zobrazit souřadné systémy | Ukáže nebo skryje souřadné systémy v pohledu |  | pohled |

## Díl

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `body.new` | Těleso | Přidá do dílu prázdné těleso |  | změna |
| `sketch.new` | Náčrt | Založí náčrt na rovině nebo ploše |  | formulář |
| `solid.extrude` | Vytažení | Vytáhne profil náčrtu do tělesa |  | formulář |
| `solid.extrude_cut` | Vybrání | Vyřízne profil náčrtu z tělesa |  | formulář |
| `solid.revolve` | Rotace | Otočí profil náčrtu kolem osy v těleso |  | formulář |
| `solid.revolve_cut` | Rotační vybrání | Vyřízne profil náčrtu otočený kolem osy |  | formulář |
| `solid.sweep` | Tažení po křivce | Povede profil po vodicí křivce v těleso |  | formulář |
| `solid.sweep_cut` | Vybrání po křivce | Vyřízne profil vedený po vodicí křivce |  | formulář |
| `solid.hole` | Díra | Vyvrtá díru s průměrem, hloubkou, závitem nebo zahloubením |  | formulář |
| `solid.fillet` | Zaoblení hran | Zaoblí vybrané hrany poloměrem |  | formulář |
| `solid.chamfer` | Sražení | Sraží vybrané hrany |  | formulář |
| `solid.draft` | Úkos | Nakloní plochy o úhel úkosu pro odlévání |  | formulář |
| `solid.shell` | Skořepina | Vyduté těleso se stěnami dané tloušťky |  | formulář |
| `solid.move_face` | Posunout plochu | Posune plochy nebo celý otvor o vzdálenost |  | formulář |
| `solid.thickness` | Tloušťka | Změní tloušťku vybraných ploch |  | formulář |
| `solid.remove_face` | Odstranit plochu | Odstraní plochy a těleso zacelí |  | formulář |
| `surface.thicken` | Zesílená plocha | Dá ploše tloušťku z jedné nebo z obou stran |  | formulář |
| `solid.add` | Sjednotit | Připojí vybrané těleso k pracovnímu objektu |  | formulář |
| `surface.solid` | Těleso z ploch | Udělá z plochy těleso a uzavře její rovinné otvory |  | formulář |

## Společné

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `transform.translate` | Posunout | Posune těleso nebo okopíruje plochu ve směru |  | formulář |
| `transform.rotate` | Otočit | Otočí těleso nebo okopíruje otočenou plochu kolem osy |  | formulář |
| `transform.symmetry` | Symetrie | Zrcadlí těleso nebo plochu podle roviny, přímky nebo bodu |  | formulář |
| `transform.scale` | Měřítko | Zvětší nebo zmenší prvek kolem bodu v poměru |  | formulář |
| `transform.affinity` | Afinita | Natáhne prvek různými poměry ve třech osách |  | formulář |
| `transform.split` | Rozdělit | Rozdělí těleso, plochu nebo křivku jiným prvkem |  | formulář |
| `surface.trim` | Ořez | Ořízne dvě plochy nebo dvě křivky navzájem a zbylé části spojí |  | formulář |
| `pattern.mirror` | Zrcadlit | Přidá zrcadlenou kopii tělesa podle roviny |  | formulář |
| `pattern.repeat` | Obdélníkové pole | Rozmístí prvek do řad a sloupců |  | formulář |
| `surface.check` | Kontrola geometrie | Vypíše vady těles a ukáže, kde jsou |  | formulář |

## Křivky a plochy

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `surface.sphere` | Koule | Vytvoří kouli |  | formulář |
| `surface.cylinder` | Válec | Vytvoří válec |  | formulář |
| `surface.offset` | Odsazení | Vytvoří plochu v odstupu od jiné |  | formulář |
| `surface.sweep` | Tažená plocha | Povede profil po vodicí křivce v plochu |  | formulář |
| `surface.loft` | Plocha z průřezů | Vytvoří plochu přes křivky řezů podle vodicích křivek |  | formulář |
| `curve.point` | Bod | Vytvoří bod ze souřadnic, na křivce nebo mezi dvěma body |  | formulář |
| `curve.line` | Přímka | Vytvoří přímku mezi body, ve směru nebo pod úhlem |  | formulář |
| `curve.circle` | Kružnice | Vytvoří kružnici ze středu, bodů nebo tečny |  | formulář |
| `curve.spline` | Spline | Vytvoří hladkou křivku body, popřípadě s tečnami |  | formulář |
| `curve.helix` | Šroubovice | Vytvoří šroubovici kolem osy; v nabídce tlačítka je spirála v rovině nebo na ploše |  | formulář |
| `surface.project` | Průmět | Promítne křivku na plochu ve směru |  | formulář |
| `surface.intersect` | Průnik | Vytvoří křivku, kde se dvě plochy nebo roviny potkají |  | formulář |
| `curve.boundary` | Hranice | Vezme okraj plochy jako křivku; v nabídce tlačítka je vyjmutí ploch |  | formulář |
| `surface.extrude` | Vytažená plocha | Vytvoří plochu z náčrtu nebo hrany |  | formulář |
| `surface.revolve` | Rotační plocha | Vytvoří plochu otočením náčrtu nebo křivky kolem osy |  | formulář |
| `surface.fill` | Výplň | Uzavře otvor plochou přes jeho hrany a křivky |  | formulář |
| `solid.plane` | Rovina | Vytvoří novou rovinu pro náčrt |  | formulář |
| `solid.axis` | Osa | Vytvoří osu díry, válce nebo kužele |  | formulář |
| `surface.join` | Spojit | Spojí plochy nebo křivky v jednu |  | formulář |
| `surface.heal` | Opravit plochy | Zavře mezery mezi plochami |  | formulář |

## Nástroje

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `tools.update` | Aktualizovat | Aktualizuje vložené kopie s propojením |  | změna |
| `axis.system` | Osový systém | Vytvoří místní souřadný systém v bodě, podle hran nebo ploch |  | formulář |
| `measure.between` | Změřit mezi prvky | Změří vzdálenost a úhel mezi dvěma prvky |  | formulář |
| `measure.item` | Změřit prvek | Změří délku, poloměr, plochu nebo objem jednoho prvku |  | formulář |
| `measure.inertia` | Změřit setrvačnost | Změří objem, hmotnost a moment setrvačnosti tělesa nebo celku |  | formulář |

## Vazby

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `assembly.insert` | Vložit díl | Vloží do sestavy díl ze souboru |  | formulář |
| `assembly.coincidence` | Vazba ztotožnění: roviny v jedné rovině, osy souosé, body na sobě | Spojí roviny, osy nebo body, aby splynuly |  | formulář |
| `assembly.contact` | Vazba dotyku: plochy se dotýkají | Přiloží dvě plochy k sobě |  | formulář |
| `assembly.offset` | Vazba odsazení: prvky ve vzdálenosti | Drží dva prvky v zadané vzdálenosti |  | formulář |
| `assembly.angle` | Úhlová vazba | Drží dva prvky v zadaném úhlu |  | formulář |
| `assembly.fix` | Ukotvit / uvolnit: vybraný díl zůstane na místě (znovu: volný) | Ukotví součást na místě nebo ji zase uvolní |  | formulář |
| `assembly.fix_together` | Pevná skupina: vybrané díly se pohybují jako jeden | Spojí vybrané součásti, aby se pohybovaly jako jedna |  | formulář |
| `assembly.interference` | Kontrola kolizí: najde díly, které se prostupují | Vypíše díly, které se prostupují nebo dotýkají |  | formulář |
| `assembly.freedom` | Stupně volnosti: co se hýbe | Vypíše, co se ještě může hýbat, s manipulátorem |  | formulář |
| `assembly.marks` | Značky vazeb | Zobrazí nebo skryje značky vazeb |  | pohled |

## Výkres

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `drawing.delete` | Smazat výběr | Smaže vybrané prvky výkresu |  | změna |
| `drawing.export` | Export výkresu: PDF, SVG, DXF nebo DWG | Uloží výkres do PDF, SVG, DXF nebo DWG |  | dialog |
| `drawing.print` | Tisknout list ve skutečné velikosti | Vytiskne list v jeho skutečné velikosti |  | dialog |
| `drawing.update` | Aktualizovat: znovu promítnout pohledy z modelu | Promítne pohledy znovu z modelu |  | změna |
| `drawing.fit` | Přizpůsobit list oknu | Vejde list do okna |  | pohled |

## Rámečky

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `drawing.show_frames` | Rámečky pohledů: zobrazit nebo skrýt | Ukáže nebo skryje rámečky pohledů |  | pohled |
| `drawing.show_sheet` | Rám listu a razítko: zobrazit nebo skrýt | Ukáže nebo skryje okraj listu a rohové razítko |  | pohled |

## Náčrtník

| Id | Název | Co dělá | Klávesa | Druh |
|---|---|---|---|---|
| `sketch.select` | Výběr | Vybírá a posouvá prvky náčrtu |  | formulář |
| `sketch.line` | Přímka | Kreslí úsečky od bodu k bodu |  | formulář |
| `sketch.point` | Bod | Umístí bod |  | formulář |
| `sketch.text` | Text v náčrtu | Napíše do náčrtu text jako obrysy |  | formulář |
| `sketch.axis` | Osa (čára, kolem které otáčí rotace a rotační vybrání) | Nakreslí osu, kolem které se otáčí rotace |  | formulář |
| `sketch.corner` | Zaoblení rohu (dvě čáry) | Zaoblí roh dvou úseček poloměrem |  | formulář |
| `sketch.dimension` | Kóta (dvojklikem na hodnotu ji změníš) | Zadá prvku rozměr; dvojklikem na hodnotu ji změníte |  | formulář |
| `sketch.project_view_edge` | Promítnout hranu pohledu | Převezme hranu pohledu do jeho náčrtu |  | formulář |
| `sketch.auto_constrain` | Zavazbit automaticky | Najde vazby a kóty pro celý náčrt |  | změna |
| `sketch.import_drawing` | Vložit kresbu DXF nebo SVG | Vloží do náčrtu kresbu DXF nebo SVG |  | dialog |
| `sketch.construction` | Konstrukční prvek (nové křivky jsou pomocné, čárkované) | Nové křivky budou pomocné a čárkované |  | pohled |
| `sketch.grid` | Mřížka (zobrazená, kliknutí se na ni přichytávají) | Ukáže mřížku a přichytává k ní kliknutí |  | pohled |
| `sketch.view` | Pohled na náčrt | Podívá se kolmo na rovinu náčrtu |  | pohled |
| `sketch.exit` | Ukončit náčrt | Dokončí náčrt a vrátí se do dílu |  | změna |
