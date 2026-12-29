//! The words a drawing writes by itself, in the program's language
//! (Modeleta): the application says it in `MODELETA_DRAWING_LANG`; anything
//! but `cs` keeps the English ones.

/// Whether the program speaks Czech, which also has a new drawing write a
/// decimal comma.
pub fn czech() -> bool {
    std::env::var_os("MODELETA_DRAWING_LANG").is_some_and(|v| v == "cs")
}

fn pick(english: &'static str, czech_word: &'static str) -> &'static str {
    if czech() { czech_word } else { english }
}

/// A through hole's depth.
pub fn through() -> &'static str {
    pick("THRU", "SKRZ")
}

/// A section view's label, before its letters.
pub fn section() -> &'static str {
    pick("SECTION", "ŘEZ")
}

/// An auxiliary view's label, before its letter.
pub fn view() -> &'static str {
    pick("VIEW", "POHLED")
}

/// What follows a bolt circle's diameter; a Czech drawing writes nothing,
/// the circle drawn through the holes says it.
pub fn bolt_circle() -> &'static str {
    pick("B.C.", "")
}

/// A counterbore written in words.
pub fn counterbore() -> &'static str {
    pick("CBORE", "ZAHL.")
}

/// Before a counterbore's depth.
pub fn depth() -> &'static str {
    pick("DEPTH", "HL.")
}

/// A countersink written in words.
pub fn countersink() -> &'static str {
    pick("CSK", "KUŽ. ZAHL.")
}

/// A built-in material's name as a title block writes it, by its id; any
/// other material keeps its own.
pub fn material(id: &str, name: &str) -> String {
    let czech_name = match id {
        "steel" => "Ocel",
        "stainless_steel" => "Nerezová ocel",
        "cast_iron" => "Litina",
        "aluminum" => "Hliník",
        "copper" => "Měď",
        "brass" => "Mosaz",
        "titanium" => "Titan",
        "nylon" => "Nylon",
        "polycarbonate" => "Polykarbonát",
        "glass" => "Sklo",
        "water" => "Voda",
        _ => return name.to_owned(),
    };
    // A material of the design under a built-in's id may be named its own
    // way.
    match mitcad_model_base::analysis::material(id) {
        Some(built_in) if czech() && built_in.name == name => czech_name.to_owned(),
        _ => name.to_owned(),
    }
}

/// A hole table's header.
pub fn hole_table_header() -> [&'static str; 6] {
    if czech() {
        ["OZN.", "X", "Y", "ROZMĚR", "HLOUBKA", "ZÁVIT"]
    } else {
        ["TAG", "X", "Y", "SIZE", "DEPTH", "THREAD"]
    }
}
