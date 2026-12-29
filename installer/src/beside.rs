//! What the player put beside this program: the disc's image, the making of (a film) and the printed manual, so that the
//! form comes filled in. The names are the ones the game's own setup screen goes by (transformers/src/setup_beside.cpp).
//! Only names and sizes are looked at: no file is opened.

use std::path::{Path, PathBuf};

use crate::{PAL_ISO_SIZE, USA_ISO_SIZE};

#[derive(Default, Debug, PartialEq)]
pub struct Beside {
    pub disc: Option<PathBuf>,
    pub film: Option<PathBuf>,
    pub manual: Option<PathBuf>, // (a PDF, or a folder of its pages as pictures)
}

pub const FILMS: [&str; 8] = ["mp4", "m4v", "mkv", "avi", "mov", "wmv", "webm", "pss"];

fn says(name: &str, words: &[&str]) -> bool {
    words.iter().any(|w| name.contains(w))
}

fn extension(name: &str) -> &str {
    name.rsplit_once('.').map(|(_, e)| e).unwrap_or("")
}

/// `own`: in a folder made for this ("Para instalar") any film is the film; beside the program its name must say so.
fn is_film(name: &str, own: bool) -> bool {
    FILMS.contains(&extension(name)) && (own || says(name, &["making", "hizo", "director", "behind the", "entstehung", "coulisses", "dietro le"]))
}

fn is_manual(name: &str, own: bool) -> bool {
    extension(name) == "pdf"
        && (own || says(name, &["manual", "manuel", "instruc", "anleitung", "handbuch", "notice", "istruzioni", "transformers", "armada"]))
}

fn is_picture(name: &str) -> bool {
    ["jpg", "jpeg", "png"].contains(&extension(name))
}

fn for_installing(name: &str) -> bool {
    says(name, &["para instalar", "to install"]) || ["instalar", "install", "iso", "disc", "disco"].contains(&name)
}

/// The files and the folders in a folder, by name (in small letters).
fn names(folder: &Path) -> (Vec<(String, PathBuf)>, Vec<(String, PathBuf)>) {
    let (mut files, mut folders) = (Vec::new(), Vec::new());
    for e in std::fs::read_dir(folder).into_iter().flatten().flatten().take(4000) {
        let Ok(kind) = e.file_type() else { continue };
        let item = (e.file_name().to_string_lossy().to_lowercase(), e.path());
        if kind.is_dir() {
            folders.push(item);
        } else {
            files.push(item);
        }
    }
    files.sort();
    folders.sort();
    (files, folders)
}

/// Pages as pictures: in the folder itself, or in one for each language (manual\es\01.jpg).
fn has_pages(folder: &Path) -> bool {
    let (files, folders) = names(folder);
    files.iter().any(|(n, _)| is_picture(n))
        || folders.iter().any(|(n, p)| ["en", "fr", "es", "de", "it"].contains(&n.as_str()) && names(p).0.iter().any(|(f, _)| is_picture(f)))
}

fn look_in(folder: &Path, own: bool, found: &mut Beside, american: &mut Option<PathBuf>) {
    let (files, folders) = names(folder);
    for (name, path) in files {
        if extension(&name) == "iso" {
            let size = std::fs::metadata(&path).map(|m| m.len()).unwrap_or(0);
            if size == PAL_ISO_SIZE {
                found.disc.get_or_insert(path);
            } else if size == USA_ISO_SIZE {
                american.get_or_insert(path);
            }
        } else if is_film(&name, own) {
            found.film.get_or_insert(path);
        } else if is_manual(&name, own) {
            found.manual.get_or_insert(path);
        }
    }
    for (name, path) in folders {
        if name == "manual" && has_pages(&path) {
            found.manual.get_or_insert(path);
        } else if !own && for_installing(&name) {
            look_in(&path, true, found, american);
        }
    }
}

/// What there is beside the program. With both discs there, the European one: it is the one this edition is made with.
pub fn look(folder: &Path) -> Beside {
    let (mut found, mut american) = (Beside::default(), None);
    look_in(folder, false, &mut found, &mut american);
    if found.disc.is_none() {
        found.disc = american;
    }
    found
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fresh(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("tfa_beside_{name}_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn sized(path: &Path, size: u64) {
        std::fs::File::create(path).unwrap().set_len(size).unwrap(); // (its length only: nothing is written)
    }

    #[test]
    fn a_name_beside_the_program_must_say_what_it_is() {
        assert!(is_film("transformers armada [ps2] - making of bonus video.mp4", false));
        assert!(is_film("director's cut.mkv", false));
        assert!(!is_film("holidays.mp4", false));
        assert!(is_film("holidays.mp4", true));
        assert!(!is_film("making of.txt", true));
        assert!(is_manual("transformers_usa.pdf", false) && is_manual("instrucciones.pdf", false));
        assert!(!is_manual("invoice.pdf", false) && is_manual("invoice.pdf", true));
    }

    #[test]
    fn everything_beside_the_program_is_found() {
        let dir = fresh("all");
        std::fs::write(dir.join("Making of.mp4"), b"x").unwrap();
        std::fs::write(dir.join("Manual.pdf"), b"x").unwrap();
        std::fs::write(dir.join("other.iso"), b"x").unwrap(); // (not the size of the game's disc)
        sized(&dir.join("a usa.iso"), USA_ISO_SIZE);
        assert_eq!(look(&dir), Beside {
            disc: Some(dir.join("a usa.iso")),
            film: Some(dir.join("Making of.mp4")),
            manual: Some(dir.join("Manual.pdf")),
        });
        sized(&dir.join("z europe.iso"), PAL_ISO_SIZE);
        assert_eq!(look(&dir).disc, Some(dir.join("z europe.iso")));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_folder_made_for_it_and_a_folder_of_pages_count() {
        let dir = fresh("folders");
        assert_eq!(look(&dir), Beside::default());
        std::fs::create_dir_all(dir.join("Para instalar")).unwrap();
        std::fs::write(dir.join("Para instalar").join("video.mp4"), b"x").unwrap();
        std::fs::create_dir_all(dir.join("Manual").join("es")).unwrap();
        assert_eq!(look(&dir).manual, None); // (no pages in it yet)
        std::fs::write(dir.join("Manual").join("es").join("01.jpg"), b"x").unwrap();
        let found = look(&dir);
        assert_eq!(found.film, Some(dir.join("Para instalar").join("video.mp4")));
        assert_eq!(found.manual, Some(dir.join("Manual")));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
