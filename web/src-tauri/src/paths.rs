use std::env;
use std::io;
use std::path::{Path, PathBuf};

pub(crate) struct RuntimePaths {
    pub(crate) working_directory: PathBuf,
    pub(crate) data: PathBuf,
    examples: Option<PathBuf>,
    core_candidates: Vec<PathBuf>,
}

impl RuntimePaths {
    pub(crate) fn discover(user_data: &Path) -> io::Result<Self> {
        let exe = env::current_exe()?;
        let install = exe.parent().ok_or_else(|| io::Error::new(
            io::ErrorKind::NotFound, "desktop executable has no parent directory",
        ))?;
        let core = format!("uc_sidecar{}", env::consts::EXE_SUFFIX);
        let cwd = env::current_dir()?;
        let override_path = |key| env::var_os(key)
            .filter(|value| !value.is_empty()).map(|value| cwd.join(value));

        let mut candidates: Vec<_> = override_path("UC_SIDECAR").into_iter().collect();
        let (working_directory, default_data, examples) = if tauri::is_dev() {
            // The development launcher may use a Cargo target directory outside the checkout.
            let root = Path::new(env!("CARGO_MANIFEST_DIR")).ancestors().nth(2)
                .expect("src-tauri is inside the web directory").to_owned();
            candidates.push(root.join("build").join(&core));
            candidates.push(root.join("web/src-tauri/binaries").join(&core));
            let data = root.join("data");
            (root, data, None)
        } else {
            candidates.push(install.join(&core));
            (install.to_owned(), user_data.join("data"), Some(install.join("data")))
        };
        let data = override_path("UC_DATA_DIR").unwrap_or(default_data);
        Ok(Self {
            working_directory,
            examples: examples.filter(|path| *path != data),
            data,
            core_candidates: candidates,
        })
    }

    pub(crate) fn sidecar(&self) -> Result<&Path, String> {
        self.core_candidates.iter().find(|path| path.is_file()).map(PathBuf::as_path)
            .ok_or_else(|| format!("missing desktop core: {}", self.core_candidates.iter()
                .map(|path| path.display().to_string()).collect::<Vec<_>>().join(", ")))
    }

    pub(crate) fn cities(&self) -> Result<PathBuf, String> {
        let path = self.data.join("cities");
        std::fs::create_dir_all(&path)
            .map_err(|error| format!("cannot open city library {}: {error}", path.display()))?;
        Ok(path)
    }

    pub(crate) fn import_roots<'a>(&'a self, selected: Option<&'a Path>) -> impl Iterator<Item = &'a Path> {
        let root = selected.filter(|path| *path != self.data.join("cities"))
            .unwrap_or(&self.data);
        std::iter::once(root).chain(self.examples.as_deref().filter(|path| *path != root))
    }
}
