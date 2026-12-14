use serde::{Deserialize, Serialize};
use std::{
    fs, io,
    path::{Path, PathBuf},
};

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Options {
    pub theme: String,
    pub palette: usize,
    pub size: usize,
    pub top: bool,
    pub align: usize,
    pub clock: bool,
    pub date: bool,
    pub seconds: bool,
    pub running: bool,
    pub fullscreen: bool,
    pub minimize: bool,
    pub reduce: bool,
}

impl Default for Options {
    fn default() -> Self {
        Self {
            theme: "system".into(),
            palette: 0,
            size: 1,
            top: false,
            align: 1,
            clock: true,
            date: true,
            seconds: false,
            running: true,
            fullscreen: true,
            minimize: true,
            reduce: false,
        }
    }
}

impl Options {
    pub fn valid(&self) -> bool {
        matches!(self.theme.as_str(), "system" | "light" | "dark")
            && self.palette < 6
            && self.size < 3
            && self.align < 3
    }

    pub fn bounds(&self, work: [i32; 4], dpi: u32, count: usize) -> [i32; 4] {
        let [left, top, right, bottom] = work;
        let px = |dip: i32| (dip * dpi as i32 + 48) / 96;
        let height = [56, 64, 76][self.size];
        let slot = height - 16;
        let clock = if !self.clock {
            0
        } else if self.seconds {
            100
        } else {
            82
        };
        let content = 16
            + slot * 2
            + clock
            + if count == 0 {
                0
            } else {
                34 + (slot + 4) * count as i32 - 4
            };
        let gap = px(16);
        let width = px(content).min(right - left - 2 * gap).max(1);
        let x = [left + gap, (right + left - width) / 2, right - gap - width][self.align];
        let y = if self.top {
            top + gap
        } else {
            bottom - gap - px(height)
        };
        [x, y, width, px(height)]
    }
}

#[derive(Clone, Default, Serialize, Deserialize, PartialEq, Debug)]
pub struct Profile {
    pub options: Options,
    pub pins: Vec<PathBuf>,
}

pub fn supported(path: &Path) -> bool {
    path.is_absolute()
        && path
            .extension()
            .is_some_and(|ext| ext.eq_ignore_ascii_case("exe") || ext.eq_ignore_ascii_case("lnk"))
}

impl Profile {
    pub fn load(path: &Path) -> anyhow::Result<Self> {
        let data: Self = serde_json::from_slice(&fs::read(path)?)?;
        anyhow::ensure!(
            data.options.valid() && data.pins.len() <= 32 && data.pins.iter().all(|p| supported(p)),
            "설정 파일을 확인하세요."
        );
        Ok(data)
    }

    pub fn save(&self, path: &Path) -> io::Result<()> {
        let tmp = path.with_extension("tmp");
        fs::write(&tmp, serde_json::to_vec_pretty(self)?)?;
        fs::rename(tmp, path)
    }

    pub fn add(&mut self, path: PathBuf) -> anyhow::Result<()> {
        anyhow::ensure!(supported(&path), "실행 파일이나 바로 가기를 선택하세요.");
        anyhow::ensure!(
            !self
                .pins
                .iter()
                .any(|p| p.as_os_str().eq_ignore_ascii_case(path.as_os_str())),
            "이미 고정된 앱입니다."
        );
        anyhow::ensure!(self.pins.len() < 32, "최대 32개까지 고정할 수 있습니다.");
        self.pins.push(path);
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn layout_respects_work_area_and_scale() {
        for dpi in [96, 120, 144, 192] {
            for align in 0..3 {
                for size in 0..3 {
                    for top in [true, false] {
                        let o = Options {
                            align,
                            size,
                            top,
                            ..Default::default()
                        };
                        for count in [0, 1, 6, 32, 99] {
                            let [x, y, w, h] = o.bounds([-1040, 32, 0, 740], dpi, count);
                            assert!(x >= -1040 && x + w <= 0 && y >= 32 && y + h <= 740);
                            assert_eq!(y < 300, top);
                        }
                    }
                }
            }
        }
    }

    #[test]
    fn invalid_prefs_and_pins_are_rejected() {
        let mut p = Profile::default();
        assert!(p.add("cmd.exe".into()).is_err());
        assert!(p.add(r"C:\Test.bat".into()).is_err());
        p.add(r"C:\Test.exe".into()).unwrap();
        assert!(p.add(r"c:\test.EXE".into()).is_err());
        p.options.palette = 6;
        assert!(!p.options.valid());
    }

    #[test]
    fn replace_and_reload() {
        let file = std::env::temp_dir().join(format!("lunetra-{}.json", std::process::id()));
        let mut p = Profile::default();
        p.save(&file).unwrap();
        p.add(r"C:\작업\그림.lnk".into()).unwrap();
        p.options.top = true;
        p.save(&file).unwrap();
        assert_eq!(Profile::load(&file).unwrap(), p);
        fs::remove_file(file).unwrap();
    }
}
