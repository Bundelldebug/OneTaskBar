use serde::Serialize;
use std::time::{Duration, Instant};

pub struct Focus {
    started: Option<Instant>,
    elapsed: Duration,
    minutes: u32,
    last: Option<Reading>,
}

#[derive(Clone, Copy, Debug, Serialize, PartialEq)]
pub struct Reading {
    pub minutes: u32,
    pub seconds: u64,
    pub running: bool,
    pub finished: bool,
}

impl Default for Focus {
    fn default() -> Self {
        Self {
            started: None,
            elapsed: Duration::ZERO,
            minutes: 25,
            last: None,
        }
    }
}
impl Focus {
    pub fn command(&mut self, op: &str, minutes: u32, now: Instant) {
        match op {
            "set" if matches!(minutes, 0 | 5 | 15 | 25 | 50) => {
                self.minutes = minutes;
                self.elapsed = Duration::ZERO;
                self.started = None;
            }
            "reset" => {
                self.elapsed = Duration::ZERO;
                self.started = None;
            }
            "toggle" => {
                if let Some(start) = self.started.take() {
                    self.elapsed += now.saturating_duration_since(start);
                } else {
                    if self.minutes > 0 && self.elapsed.as_secs() >= self.minutes as u64 * 60 {
                        self.elapsed = Duration::ZERO;
                    }
                    self.started = Some(now);
                }
            }
            _ => {}
        }
    }
    pub fn update(&mut self, now: Instant, force: bool) -> Option<Reading> {
        let elapsed = (self.elapsed
            + self
                .started
                .map(|start| now.saturating_duration_since(start))
                .unwrap_or_default())
        .as_secs();
        let goal = self.minutes as u64 * 60;
        let finished = goal != 0 && elapsed >= goal;
        if finished {
            self.elapsed = Duration::from_secs(goal);
            self.started = None;
        }
        let value = Reading {
            minutes: self.minutes,
            seconds: if goal == 0 {
                elapsed
            } else {
                goal.saturating_sub(elapsed)
            },
            running: self.started.is_some(),
            finished,
        };
        if !force && self.last == Some(value) {
            return None;
        }
        self.last = Some(value);
        Some(value)
    }
}

#[test]
fn deadlines_survive_pauses_and_skipped_ticks() {
    let mut session = Focus::default();
    let start = Instant::now();
    let at = |sec| start + Duration::from_secs(sec);
    session.command("toggle", 0, start);
    session.command("toggle", 0, at(5));
    assert_eq!(session.update(at(100), false).unwrap().seconds, 1495);
    assert_eq!(session.update(at(110), false), None);
    session.command("toggle", 0, at(120));
    assert!(session.update(at(1619), false).unwrap().finished);
    session.command("set", 0, at(1620));
    session.command("toggle", 0, at(1620));
    assert_eq!(session.update(at(1700), false).unwrap().seconds, 80);
}
