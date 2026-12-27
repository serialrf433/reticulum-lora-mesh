//! Is there a newer version of this app? Asks the project's page on GitHub; sends nothing but the
//! question. Installing stays with the operator.

use serde::Serialize;

const RELEASES: &str = "https://api.github.com/repos/thatSFguy/reticulum-lora-mesh/releases?per_page=30";
/// The only pages the app opens in the browser
pub const PAGES: &str = "https://github.com/thatSFguy/reticulum-lora-mesh/releases/";

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Update {
    pub version: String,
    pub url: String,
}

fn version(s: &str) -> Option<(u32, u32, u32)> {
    let mut it = s.split('.').map(|p| p.parse().ok());
    let v = (it.next()??, it.next()??, it.next()??);
    it.next().is_none().then_some(v)
}

/// The newest published app newer than `current`, from GitHub's list of releases (which also
/// holds the firmware's, and drafts for the owner)
pub fn newer(json: &str, current: &str) -> Option<Update> {
    let have = version(current)?;
    let list: Vec<serde_json::Value> = serde_json::from_str(json).ok()?;
    list.iter()
        .filter(|r| r["draft"] == false && r["prerelease"] == false)
        .filter_map(|r| {
            let v = r["tag_name"].as_str()?.strip_prefix("app-v")?;
            Some((version(v)?, v))
        })
        .max()
        .filter(|(n, _)| *n > have)
        .map(|(_, v)| Update { version: v.into(), url: format!("{PAGES}tag/app-v{v}") })
}

pub fn check() -> Result<Option<Update>, String> {
    let text = ureq::get(RELEASES)
        .header("User-Agent", concat!("RLM-desktop/", env!("CARGO_PKG_VERSION")))
        .header("Accept", "application/vnd.github+json")
        .call()
        .and_then(|mut r| r.body_mut().with_config().limit(4 * 1024 * 1024).read_to_string())
        .map_err(|e| format!("Could not ask GitHub: {e}"))?;
    Ok(newer(&text, env!("CARGO_PKG_VERSION")))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn r(tag: &str, draft: bool, pre: bool) -> String {
        format!(r#"{{"tag_name":"{tag}","draft":{draft},"prerelease":{pre}}}"#)
    }

    #[test]
    fn finds_the_newest_app() {
        let l = format!("[{},{},{},{},{}]", r("v0.99.0", false, false), r("app-v0.2.9", false, false), r("app-v0.2.10", false, false), r("app-v0.4.0", true, false), r("app-v0.3.0", false, true));
        let u = newer(&l, "0.2.4").unwrap();
        assert_eq!(u.version, "0.2.10", "numbers, not text; no firmware, draft or pre-release");
        assert_eq!(u.url, "https://github.com/thatSFguy/reticulum-lora-mesh/releases/tag/app-v0.2.10");
        assert_eq!(newer(&l, "0.2.10"), None);
        assert_eq!(newer(&l, "0.3.0"), None);
    }

    #[test]
    fn nonsense_is_no_update() {
        for s in ["", "{}", "[]", r#"[{"tag_name":5}]"#, r#"[{"tag_name":"app-v1.2","draft":false,"prerelease":false}]"#, r#"[{"tag_name":"app-v9.9.9/../../x","draft":false,"prerelease":false}]"#] {
            assert_eq!(newer(s, "0.2.4"), None, "{s}");
        }
    }

    #[test]
    #[ignore] // asks GitHub
    fn asks_github() {
        check().unwrap();
    }
}
