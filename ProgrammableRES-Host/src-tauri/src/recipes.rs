//! 自动化工步方案持久化存储与 JSON / CSV 配置文件导入导出模块

use crate::protocol::{PRES_MAX_OHM, PRES_MIN_OHM, PRES_STEP_OHM};
use chrono::Local;
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::PathBuf;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct WorkStep {
    pub name: String,
    pub ohm: u32,
    pub hold_ms: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct StepRecipe {
    #[serde(default = "default_schema_version")]
    pub schema_version: u32,
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub description: String,
    /// "keep_last" | "loop"
    #[serde(default = "default_end_action")]
    pub end_action: String,
    /// loop_count = 0 表示无限循环；>0 表示循环指定轮次
    #[serde(default)]
    pub loop_count: u32,
    #[serde(default = "default_true")]
    pub lock_panel: bool,
    #[serde(default)]
    pub updated_at: String,
    pub steps: Vec<WorkStep>,
}

fn default_schema_version() -> u32 {
    1
}
fn default_end_action() -> String {
    "keep_last".to_string()
}
fn default_true() -> bool {
    true
}

pub fn recipes_dir() -> Result<PathBuf, String> {
    let base = std::env::var_os("LOCALAPPDATA")
        .map(PathBuf::from)
        .or_else(|| std::env::current_exe().ok().and_then(|p| p.parent().map(|d| d.to_path_buf())))
        .unwrap_or_else(|| PathBuf::from("."));
    let dir = base.join("ProgrammableRES-Studio").join("recipes");
    fs::create_dir_all(&dir).map_err(|e| format!("创建方案目录失败: {}", e))?;
    Ok(dir)
}

fn sanitize_id(id: &str) -> String {
    let clean: String = id
        .chars()
        .map(|c| {
            if c.is_ascii_alphanumeric() || c == '-' || c == '_' {
                c
            } else {
                '_'
            }
        })
        .collect();
    if clean.is_empty() {
        format!("recipe_{}", Local::now().timestamp_millis())
    } else {
        clean
    }
}

pub fn validate_and_normalize(mut recipe: StepRecipe) -> Result<StepRecipe, String> {
    recipe.schema_version = 1;
    recipe.name = recipe.name.trim().to_string();
    if recipe.name.is_empty() {
        recipe.name = "未命名工步方案".to_string();
    }
    recipe.id = sanitize_id(&recipe.id);
    if recipe.end_action != "keep_last" && recipe.end_action != "loop" {
        recipe.end_action = "keep_last".to_string();
    }
    if recipe.steps.is_empty() {
        return Err("工步列表不能为空，请至少添加 1 个工步".to_string());
    }
    for (idx, step) in recipe.steps.iter_mut().enumerate() {
        if step.ohm < PRES_MIN_OHM || step.ohm > PRES_MAX_OHM {
            return Err(format!(
                "第 {} 步阻值 {} Ω 超出范围 ({} ~ {} Ω)",
                idx + 1,
                step.ohm,
                PRES_MIN_OHM,
                PRES_MAX_OHM
            ));
        }
        // 自动对齐到 100 Ω 步进
        step.ohm = ((step.ohm + PRES_STEP_OHM / 2) / PRES_STEP_OHM) * PRES_STEP_OHM;
        step.ohm = step.ohm.clamp(PRES_MIN_OHM, PRES_MAX_OHM);
        if step.hold_ms < 20 {
            step.hold_ms = 20;
        }
        step.name = step.name.trim().to_string();
    }
    recipe.updated_at = Local::now().format("%Y-%m-%d %H:%M:%S").to_string();
    Ok(recipe)
}

fn default_demo_recipes() -> Vec<StepRecipe> {
    let now = Local::now().format("%Y-%m-%d %H:%M:%S").to_string();
    vec![
        StepRecipe {
            schema_version: 1,
            id: "default_calibration".to_string(),
            name: "标准十进制校准工步".to_string(),
            description: "100Ω ~ 100kΩ 典型多点校验，结束后保留最后一步".to_string(),
            end_action: "keep_last".to_string(),
            loop_count: 0,
            lock_panel: true,
            updated_at: now.clone(),
            steps: vec![
                WorkStep { name: "零点 100Ω".into(), ohm: 100, hold_ms: 800 },
                WorkStep { name: "基准 1kΩ".into(), ohm: 1_000, hold_ms: 1000 },
                WorkStep { name: "中档 10kΩ".into(), ohm: 10_000, hold_ms: 1000 },
                WorkStep { name: "高档 50kΩ".into(), ohm: 50_000, hold_ms: 1200 },
                WorkStep { name: "百千欧 100kΩ".into(), ohm: 100_000, hold_ms: 1500 },
            ],
        },
        StepRecipe {
            schema_version: 1,
            id: "default_ntc_cycle".to_string(),
            name: "温度传感器模拟循环".to_string(),
            description: "模拟 NTC 阻值阶梯往复变化（循环执行）".to_string(),
            end_action: "loop".to_string(),
            loop_count: 0,
            lock_panel: true,
            updated_at: now,
            steps: vec![
                WorkStep { name: "低温 25kΩ".into(), ohm: 25_000, hold_ms: 1000 },
                WorkStep { name: "常温 10kΩ".into(), ohm: 10_000, hold_ms: 1000 },
                WorkStep { name: "中温 4.7kΩ".into(), ohm: 4_700, hold_ms: 1000 },
                WorkStep { name: "高温 1.2kΩ".into(), ohm: 1_200, hold_ms: 1000 },
            ],
        },
    ]
}

pub fn list_recipes() -> Result<Vec<StepRecipe>, String> {
    let dir = recipes_dir()?;
    let mut out = Vec::new();

    if let Ok(entries) = fs::read_dir(&dir) {
        for entry in entries.flatten() {
            let path = entry.path();
            if path.extension().and_then(|e| e.to_str()) == Some("json") {
                if let Ok(content) = fs::read_to_string(&path) {
                    if let Ok(recipe) = serde_json::from_str::<StepRecipe>(&content) {
                        out.push(recipe);
                    }
                }
            }
        }
    }

    if out.is_empty() {
        for demo in default_demo_recipes() {
            let _ = save_recipe(demo.clone());
            out.push(demo);
        }
    }

    out.sort_by(|a, b| b.updated_at.cmp(&a.updated_at));
    Ok(out)
}

pub fn save_recipe(recipe: StepRecipe) -> Result<StepRecipe, String> {
    let normalized = validate_and_normalize(recipe)?;
    let dir = recipes_dir()?;
    let path = dir.join(format!("{}.json", normalized.id));
    let json = serde_json::to_string_pretty(&normalized)
        .map_err(|e| format!("序列化工步方案失败: {}", e))?;
    fs::write(&path, json).map_err(|e| format!("写入工步方案失败: {}", e))?;
    Ok(normalized)
}

pub fn delete_recipe(id: &str) -> Result<(), String> {
    let dir = recipes_dir()?;
    let path = dir.join(format!("{}.json", sanitize_id(id)));
    if path.exists() {
        fs::remove_file(&path).map_err(|e| format!("删除工步方案失败: {}", e))?;
    }
    Ok(())
}

pub fn export_recipe_dialog(recipe: StepRecipe, format: &str) -> Result<Option<String>, String> {
    let normalized = validate_and_normalize(recipe)?;
    let is_csv = format.eq_ignore_ascii_case("csv");
    let ext = if is_csv { "csv" } else { "json" };
    let default_name = format!("{}.{}", normalized.name.replace(['\\', '/', ':', '*', '?', '"', '<', '>', '|'], "_"), ext);

    let dialog = if is_csv {
        rfd::FileDialog::new()
            .set_title("导出工步配置 (CSV)")
            .set_file_name(&default_name)
            .add_filter("CSV 表格 (*.csv)", &["csv"])
    } else {
        rfd::FileDialog::new()
            .set_title("导出工步配置 (JSON)")
            .set_file_name(&default_name)
            .add_filter("工步配置文件 (*.json)", &["json"])
    };

    let Some(path) = dialog.save_file() else {
        return Ok(None);
    };

    let content = if is_csv {
        // UTF-8 BOM 方便 Excel 直接打开不乱码
        let mut s = String::from("\u{FEFF}工步序号,工步名称,目标阻值(Ohm),保持时间(ms)\r\n");
        for (i, st) in normalized.steps.iter().enumerate() {
            let safe_name = st.name.replace(',', " ");
            s.push_str(&format!("{},{},{},{}\r\n", i + 1, safe_name, st.ohm, st.hold_ms));
        }
        s
    } else {
        serde_json::to_string_pretty(&normalized)
            .map_err(|e| format!("序列化导出 JSON 失败: {}", e))?
    };

    fs::write(&path, content).map_err(|e| format!("导出写入文件失败: {}", e))?;
    Ok(Some(path.to_string_lossy().to_string()))
}

fn parse_ohm_str(raw: &str) -> Option<u32> {
    let s = raw.trim().to_lowercase().replace(['ω', ','], "").replace("ohm", "");
    let s = s.trim();
    if s.is_empty() {
        return None;
    }
    let (num_str, mult) = if let Some(stripped) = s.strip_suffix('k') {
        (stripped.trim(), 1000.0)
    } else {
        (s, 1.0)
    };
    let val: f64 = num_str.parse().ok()?;
    if !val.is_finite() || val <= 0.0 {
        return None;
    }
    let ohms = (val * mult).round() as u32;
    let aligned = ((ohms + 50) / 100) * 100;
    Some(aligned.clamp(PRES_MIN_OHM, PRES_MAX_OHM))
}

fn parse_csv_recipe(file_stem: &str, content: &str) -> Result<StepRecipe, String> {
    let clean = content.trim_start_matches('\u{FEFF}');
    let mut steps = Vec::new();
    for line in clean.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let cols: Vec<&str> = trimmed.split(',').map(|c| c.trim()).collect();
        // 支持 4列 (序号,名称,阻值,保持ms) 或 3列 (名称,阻值,保持ms) 或 2列 (阻值,保持ms)
        let parsed = if cols.len() >= 4 {
            parse_ohm_str(cols[2]).and_then(|ohm| {
                cols[3].parse::<u32>().ok().map(|hold_ms| WorkStep {
                    name: cols[1].to_string(),
                    ohm,
                    hold_ms: hold_ms.max(20),
                })
            })
        } else if cols.len() == 3 {
            // 可能是 (名称,阻值,ms) 或 (阻值,ms,名称)
            if let (Some(ohm), Ok(hold_ms)) = (parse_ohm_str(cols[1]), cols[2].parse::<u32>()) {
                Some(WorkStep {
                    name: cols[0].to_string(),
                    ohm,
                    hold_ms: hold_ms.max(20),
                })
            } else if let (Some(ohm), Ok(hold_ms)) = (parse_ohm_str(cols[0]), cols[1].parse::<u32>())
            {
                Some(WorkStep {
                    name: cols[2].to_string(),
                    ohm,
                    hold_ms: hold_ms.max(20),
                })
            } else {
                None
            }
        } else if cols.len() == 2 {
            parse_ohm_str(cols[0]).and_then(|ohm| {
                cols[1].parse::<u32>().ok().map(|hold_ms| WorkStep {
                    name: format!("工步 {}", steps.len() + 1),
                    ohm,
                    hold_ms: hold_ms.max(20),
                })
            })
        } else {
            None
        };

        if let Some(st) = parsed {
            steps.push(st);
        }
    }

    if steps.is_empty() {
        return Err("CSV 中未解析到有效工步，请确认格式为「名称,阻值,保持ms」或导出的标准格式".to_string());
    }

    validate_and_normalize(StepRecipe {
        schema_version: 1,
        id: format!("import_{}", Local::now().timestamp_millis()),
        name: file_stem.to_string(),
        description: "从 CSV 文件导入".to_string(),
        end_action: "keep_last".to_string(),
        loop_count: 0,
        lock_panel: true,
        updated_at: String::new(),
        steps,
    })
}

pub fn import_recipe_dialog() -> Result<Option<StepRecipe>, String> {
    let Some(path) = rfd::FileDialog::new()
        .set_title("导入工步配置文件")
        .add_filter("工步配置 (*.json, *.csv)", &["json", "csv"])
        .pick_file()
    else {
        return Ok(None);
    };

    let content = fs::read_to_string(&path).map_err(|e| format!("读取文件失败: {}", e))?;
    let ext = path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("")
        .to_lowercase();
    let stem = path
        .file_stem()
        .and_then(|s| s.to_str())
        .unwrap_or("导入工步方案");

    let mut recipe = if ext == "csv" {
        parse_csv_recipe(stem, &content)?
    } else {
        let parsed: StepRecipe = serde_json::from_str(content.trim_start_matches('\u{FEFF}'))
            .map_err(|e| format!("JSON 格式解析失败: {}", e))?;
        validate_and_normalize(parsed)?
    };

    if recipe.id.is_empty() {
        recipe.id = format!("import_{}", Local::now().timestamp_millis());
    }
    Ok(Some(recipe))
}

pub fn open_recipes_folder() -> Result<String, String> {
    let dir = recipes_dir()?;
    #[cfg(target_os = "windows")]
    {
        let _ = std::process::Command::new("explorer")
            .arg(&dir)
            .spawn();
    }
    Ok(dir.to_string_lossy().to_string())
}
