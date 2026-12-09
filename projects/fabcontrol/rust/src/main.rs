//! Emits the Rust implementation's complete transition enumeration as JSON.
//!
//!     cargo run --release --bin dump-transitions -- out.json
//!     cargo run --release --bin dump-transitions          # to stdout
//!
//! `tests/test_cross_language_transitions.py` compares this against the C++
//! implementation's enumeration and fails on any disagreement. See
//! `docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md`.

use std::io::Write as _;

fn main() -> std::process::ExitCode {
    let args: Vec<String> = std::env::args().collect();

    if args.iter().any(|a| a == "--help" || a == "-h") {
        println!("dump-transitions [OUTPUT.json]");
        println!();
        println!("Writes the complete FabControl state-machine transition enumeration");
        println!("as JSON: every (state, trigger, interlock-mask, physical-reset) case.");
        println!("With no argument, writes to stdout.");
        return std::process::ExitCode::SUCCESS;
    }
    if args.len() > 2 {
        eprintln!("dump-transitions: expected at most one output path");
        return std::process::ExitCode::from(2);
    }

    let json = fabcontrol_core::enumerate_all_json();

    if let Some(path) = args.get(1) {
        match std::fs::write(path, &json) {
            Ok(()) => {
                eprintln!(
                    "wrote {} bytes ({} entries) to {path}",
                    json.len(),
                    fabcontrol_core::enumerate_all(false).len() * 2
                );
                std::process::ExitCode::SUCCESS
            }
            Err(e) => {
                eprintln!("dump-transitions: cannot write {path}: {e}");
                std::process::ExitCode::FAILURE
            }
        }
    } else {
        let stdout = std::io::stdout();
        let mut handle = stdout.lock();
        match handle.write_all(json.as_bytes()) {
            Ok(()) => std::process::ExitCode::SUCCESS,
            Err(e) => {
                eprintln!("dump-transitions: cannot write to stdout: {e}");
                std::process::ExitCode::FAILURE
            }
        }
    }
}
