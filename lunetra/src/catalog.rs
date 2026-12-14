use crate::shell;
use anyhow::{Context, Result};
use std::{
    path::PathBuf,
    sync::mpsc,
    time::{Duration, Instant},
};

// One shared catalog for the settings search and the launcher. Refresh on demand.
pub struct Catalog {
    apps: Vec<PathBuf>,
    recent: Vec<PathBuf>,
    pending: Option<mpsc::Receiver<(Vec<PathBuf>, Vec<PathBuf>)>>,
    loaded: Option<Instant>,
    dirty: bool,
}

impl Default for Catalog {
    fn default() -> Self {
        Self {
            apps: vec![],
            recent: vec![],
            pending: None,
            loaded: None,
            dirty: false,
        }
    }
}
impl Catalog {
    pub fn request(&mut self) {
        if self
            .loaded
            .is_some_and(|t| t.elapsed() < Duration::from_secs(30))
        {
            self.dirty = true;
            return;
        }
        if self.pending.is_some() {
            return;
        }
        let (tx, rx) = mpsc::channel();
        self.pending = Some(rx);
        std::thread::spawn(move || {
            let _ = tx.send((shell::shortcuts(), shell::recent()));
        });
    }
    pub fn update(&mut self) -> Option<String> {
        if let Some(rx) = self.pending.as_ref() {
            match rx.try_recv() {
                Ok((apps, recent)) => {
                    self.apps = apps;
                    self.recent = recent;
                    self.loaded = Some(Instant::now());
                    self.pending = None;
                    self.dirty = true;
                }
                Err(mpsc::TryRecvError::Disconnected) => {
                    self.pending = None;
                    self.dirty = true;
                }
                Err(mpsc::TryRecvError::Empty) => {}
            }
        }
        if !std::mem::take(&mut self.dirty) {
            return None;
        }
        let names = |paths: &[PathBuf]| {
            serde_json::json!(paths.iter().map(|p| shell::label(p)).collect::<Vec<_>>())
        };
        Some(format!(
            "catalog({},{})",
            names(&self.apps),
            names(&self.recent)
        ))
    }
    pub fn path(&self, id: usize, document: bool) -> Result<&PathBuf> {
        let paths = if document { &self.recent } else { &self.apps };
        paths.get(id).context("항목을 찾을 수 없습니다.")
    }
}
