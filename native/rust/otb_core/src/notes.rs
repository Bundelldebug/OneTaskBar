//! The notes on the screen as they are kept in `notes.json`, so that they are there again after the app starts.

use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

const MOST: usize = 12;

#[derive(Clone, Debug, PartialEq)]
pub struct Note {
    pub id: u64,
    pub text: String,
    pub x: i32,
    pub y: i32,
    pub size: f32,
    pub alpha: f32,
    pub dark: bool,
}

impl Note {
    fn from(row: &Value) -> Option<Note> {
        let text = row["text"].as_str().filter(|text| !text.trim().is_empty())?;
        let part = |name: &str, low: f64, high: f64| row[name].as_f64().unwrap_or(1.).clamp(low, high) as f32;
        let place = |name: &str| row[name].as_i64().unwrap_or(0).clamp(-100_000, 100_000) as i32;
        Some(Note { id: row["id"].as_u64()?, text: text.into(), x: place("x"), y: place("y"), size: part("size", 0.05, 6.), alpha: part("alpha", 0.2, 1.), dark: row["dark"].as_bool().unwrap_or(false) })
    }

    fn row(&self) -> Value {
        json!({"id": self.id, "text": self.text, "x": self.x, "y": self.y, "size": self.size, "alpha": self.alpha, "dark": self.dark})
    }
}

struct Book {
    file: PathBuf,
    notes: Vec<Note>,
}

static BOOK: Mutex<Option<Book>> = Mutex::new(None);

fn read(file: &Path) -> Vec<Note> {
    let rows: Vec<Value> = std::fs::read(file).ok().and_then(|bytes| serde_json::from_slice(&bytes).ok()).unwrap_or_default();
    rows.iter().filter_map(Note::from).take(MOST).collect()
}

impl Book {
    fn write(&self) {
        let whole = self.file.with_extension("tmp");
        let rows: Vec<Value> = self.notes.iter().map(Note::row).collect();
        let _ = std::fs::write(&whole, Value::Array(rows).to_string()).and_then(|()| std::fs::rename(&whole, &self.file));
    }

    /// Put in, or in the place of the one with its number.
    fn put(&mut self, note: Note) {
        match self.notes.iter_mut().find(|each| each.id == note.id) {
            Some(each) if *each == note => return,
            Some(each) => *each = note,
            None => self.notes.push(note),
        }
        self.write();
    }

    fn drop(&mut self, id: u64) {
        let before = self.notes.len();
        self.notes.retain(|note| note.id != id);
        if self.notes.len() != before {
            self.write();
        }
    }
}

fn with(work: impl FnOnce(&mut Book)) {
    if let Some(book) = BOOK.lock().unwrap_or_else(|broken| broken.into_inner()).as_mut() {
        work(book);
    }
}

/// From now on the notes are kept in this file; those it holds.
pub fn open(file: &str) -> Vec<Note> {
    let notes = read(Path::new(file));
    *BOOK.lock().unwrap_or_else(|broken| broken.into_inner()) = Some(Book { file: file.into(), notes: notes.clone() });
    notes
}

pub fn put(note: Note) {
    with(|book| book.put(note));
}

pub fn remove(id: u64) {
    with(|book| book.drop(id));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kept_and_let_go() {
        let file = std::env::temp_dir().join(format!("otb-notes-{}.json", std::process::id()));
        let note = |id, text: &str| Note { id, text: text.into(), x: -20, y: 30, size: 1.1, alpha: 1., dark: false };
        let mut book = Book { file: file.clone(), notes: Vec::new() };
        book.put(note(1, "우유"));
        book.put(note(2, "빵"));
        book.put(Note { x: 400, ..note(1, "우유") });
        assert_eq!(read(&file), [Note { x: 400, ..note(1, "우유") }, note(2, "빵")]);
        book.drop(1);
        assert_eq!(read(&file), [note(2, "빵")]);
        std::fs::write(&file, r#"[{"id":3,"text":" ","x":0,"y":0,"size":1,"alpha":1,"dark":true},{"id":4,"text":"a","x":0,"y":0,"size":900,"alpha":0,"dark":true}]"#).unwrap();
        let odd = read(&file);
        assert_eq!((odd.len(), odd[0].size, odd[0].alpha), (1, 6., 0.2));
        std::fs::write(&file, "broken").unwrap();
        assert!(read(&file).is_empty());
        let _ = std::fs::remove_file(&file);
    }
}
