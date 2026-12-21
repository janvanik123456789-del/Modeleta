// SPDX-License-Identifier: MIT
//! What an assistant may do, as set in Modeleta's Options > AI (Modeleta).
//! The program keeps it in `.modeleta/ai.json` in the user's folder; the MCP
//! server reads it before every call, so a change holds at once. Without
//! the file nothing is limited.

use std::path::PathBuf;

use serde_json::Value;

/// Set by Modeleta's own assistant window, which is not an outside program.
const OWN_CLIENT: &str = "MODELETA_OWN_CLIENT";

fn settings_file() -> Option<PathBuf> {
    let home = std::env::var_os("USERPROFILE").or_else(|| std::env::var_os("HOME"))?;
    Some(PathBuf::from(home).join(".modeleta").join("ai.json"))
}

/// Whether the call may run under the user's settings, else why not.
pub fn check_call(tool: &str, arguments: &Value) -> Result<(), String> {
    let Some(file) = settings_file() else {
        return Ok(());
    };
    let bytes = match std::fs::read(&file) {
        Ok(bytes) => bytes,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(()),
        Err(e) => return Err(format!("Modeleta's AI settings cannot be read: {e}")),
    };
    let settings: Value = serde_json::from_slice(&bytes)
        .map_err(|e| format!("Modeleta's AI settings cannot be read: {e}"))?;
    check(
        &settings,
        std::env::var_os(OWN_CLIENT).is_some(),
        tool,
        arguments,
    )
}

fn check(settings: &Value, own: bool, tool: &str, arguments: &Value) -> Result<(), String> {
    let on = |value: &Value, default: bool| value.as_bool().unwrap_or(default);
    if !own && !on(&settings["external"], true) {
        return Err("the user has not allowed other programs to control Modeleta: \
             they can allow it in Modeleta, Options > AI"
            .to_owned());
    }
    let allowed = &settings["permissions"];
    let refuse = |key: &str, what: &str| {
        if on(&allowed[key], true) {
            Ok(())
        } else {
            Err(format!(
                "the user has not allowed the assistant to {what}. Do not retry; \
                 tell the user, who can allow it in Modeleta, Options > AI"
            ))
        }
    };
    match tool {
        "model_command" => refuse("edit", "change the model"),
        "document_create" | "document_save" => refuse("save", "create or save designs"),
        "model_export" => {
            let pdf = arguments["format"].as_str() == Some("pdf");
            let svg = arguments["format"].as_str() == Some("svg");
            if pdf || svg || arguments.get("drawing").is_some() {
                refuse("drawings", "make drawings")
            } else {
                refuse("save", "write files")
            }
        }
        "model_render" if arguments.get("path").is_some() => refuse("save", "write files"),
        _ => Ok(()),
    }
}

#[cfg(test)]
mod tests {
    use super::check;
    use serde_json::json;

    #[test]
    fn each_permission_holds_its_own_tools() {
        let s = json!({"permissions": {"drawings": true, "edit": false, "save": false}});
        let pdf = json!({"format": "pdf", "path": "a.pdf"});
        let step = json!({"format": "step", "path": "a.step"});
        assert!(check(&s, false, "model_export", &pdf).is_ok());
        assert!(check(&s, false, "model_export", &step).is_err());
        assert!(check(&s, false, "model_command", &json!({})).is_err());
        assert!(check(&s, false, "document_save", &json!({})).is_err());
        assert!(check(&s, false, "model_query", &json!({})).is_ok());
        assert!(check(&s, false, "model_render", &json!({})).is_ok());
        assert!(check(&s, false, "model_render", &json!({"path": "a.png"})).is_err());
        let none = json!({"permissions": {"drawings": false}});
        assert!(check(&none, false, "model_export", &pdf).is_err());
    }

    #[test]
    fn outside_programs_can_be_shut_out_while_the_own_window_works() {
        let s = json!({"external": false});
        assert!(check(&s, false, "model_query", &json!({})).is_err());
        assert!(check(&s, true, "model_query", &json!({})).is_ok());
    }

    #[test]
    fn settings_that_say_nothing_limit_nothing() {
        assert!(check(&json!({}), false, "document_save", &json!({})).is_ok());
    }
}
