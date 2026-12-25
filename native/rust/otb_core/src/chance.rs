//! "주사위", "동전", "뽑기 치킨, 피자", "랜덤 1-100", "로또": left to chance.

use crate::ffi::say;
use windows::Win32::Security::Cryptography::{BCryptGenRandom, BCRYPT_USE_SYSTEM_PREFERRED_RNG};

/// Evenly 0..count, from Windows' generator.
fn below(count: u64) -> Option<u64> {
    let even = u64::MAX - u64::MAX % count.max(1);
    for _ in 0..100 {
        let mut bytes = [0u8; 8];
        if unsafe { BCryptGenRandom(None, &mut bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) }.is_err() {
            return None;
        }
        let made = u64::from_le_bytes(bytes);
        if made < even {
            return Some(made % count.max(1));
        }
    }
    None
}

fn starts<'a>(text: &'a str, words: &[&str]) -> Option<&'a str> {
    words.iter().find_map(|word| text.strip_prefix(word)).filter(|rest| rest.is_empty() || rest.starts_with(' ')).map(str::trim)
}

/// `text` in small letters, `typed` as it was typed (the choices keep their letters). What came out.
pub fn draw(text: &str, typed: &str, lang: i32) -> Option<String> {
    if let Some(rest) = starts(text, &["주사위", "roll dice", "dice", "roll a die", "サイコロ", "骰子"]) {
        let count: u64 = if rest.is_empty() { 1 } else { rest.trim_end_matches('개').parse().ok()? };
        if !(1..=10).contains(&count) {
            return None;
        }
        let dice = (0..count).map(|_| below(6).map(|n| n + 1)).collect::<Option<Vec<_>>>()?;
        let shown = dice.iter().map(u64::to_string).collect::<Vec<_>>().join(" + ");
        return Some(if count == 1 { shown } else { format!("{shown} = {}", dice.iter().sum::<u64>()) });
    }
    if ["동전", "동전 던지기", "flip a coin", "coin", "コイン", "硬币", "抛硬币"].contains(&text) {
        return Some(say(lang, if below(2)? == 0 { ["앞면", "Heads", "表", "正面"] } else { ["뒷면", "Tails", "裏", "反面"] }).into());
    }
    if ["로또", "로또 번호", "lotto"].contains(&text) {
        let mut left: Vec<u64> = (1..=45).collect();
        let mut six = (0..6).map(|_| Some(left.swap_remove(below(left.len() as u64)? as usize))).collect::<Option<Vec<_>>>()?;
        six.sort_unstable();
        return Some(six.iter().map(u64::to_string).collect::<Vec<_>>().join(", "));
    }
    if let Some(rest) = starts(text, &["랜덤", "random", "난수", "乱数", "随机"]) {
        let (low, high) = ["-", "~", " to ", "부터 "].iter().find_map(|mark| rest.split_once(mark))?;
        let (low, high): (u64, u64) = (low.trim().parse().ok()?, high.trim().trim_end_matches("까지").trim().parse().ok()?);
        return (low < high && high <= 1_000_000_000_000).then(|| below(high - low + 1).map(|n| (low + n).to_string())).flatten();
    }
    let rest = starts(text, &["뽑기", "골라줘", "골라 줘", "pick", "choose", "抽選", "抽签"]).filter(|rest| !rest.is_empty())?;
    // The same number of letters off the end of what was typed.
    let skip = typed.chars().count() - rest.chars().count();
    let kept: String = typed.chars().skip(skip).collect();
    let choices: Vec<&str> = if kept.contains([',', '、', '/']) { kept.split([',', '、', '/']).collect() } else { kept.split_whitespace().collect() };
    let choices: Vec<&str> = choices.into_iter().map(str::trim).filter(|choice| !choice.is_empty()).collect();
    if choices.len() < 2 {
        return None;
    }
    Some(choices[below(choices.len() as u64)? as usize].into())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ask(text: &str) -> Option<String> {
        draw(&text.to_lowercase(), text, 0)
    }

    #[test]
    fn what_comes_out() {
        let mut faces = std::collections::HashSet::new();
        for _ in 0..300 {
            faces.insert(ask("주사위").unwrap());
        }
        assert_eq!(faces.len(), 6);
        assert!(ask("주사위 2개").unwrap().contains(" = "));
        assert!(["앞면", "뒷면"].contains(&ask("동전").unwrap().as_str()));
        for _ in 0..50 {
            let made: u64 = ask("랜덤 5-7").unwrap().parse().unwrap();
            assert!((5..=7).contains(&made));
            assert!(["Pizza", "치킨 반반"].contains(&ask("뽑기 Pizza, 치킨 반반").unwrap().as_str()));
            let six: Vec<u64> = ask("로또").unwrap().split(", ").map(|n| n.parse().unwrap()).collect();
            assert!(six.len() == 6 && six.windows(2).all(|two| two[0] < two[1]) && six[5] <= 45);
        }
    }

    #[test]
    fn not_draws() {
        for text in ["랜덤", "랜덤 7-5", "뽑기", "뽑기 하나", "주사위 0", "주사위 게임", "pickaxe a b", "random password", "동전 노래방"] {
            assert_eq!(ask(text), None, "{text}");
        }
    }
}
