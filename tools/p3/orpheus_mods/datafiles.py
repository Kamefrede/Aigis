"""Where orpheus-mods finds the build's data: the generated data schema and the capability catalogue.

In a checkout they are config/modapi/schema/schema.txt and config/modapi/capabilities.tsv (the same files the game's tables are generated
from). In the single-file tool (`orpheus-mods.pyz`, made by `orpheus_mods bundle`) they are copies inside the archive under data/. The
environment variable ORPHEUS_MODS_DATA names another directory holding both (tests)."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_FILES = {
    "schema.txt": ("config", "modapi", "schema", "schema.txt"),
    "capabilities.tsv": ("config", "modapi", "capabilities.tsv"),
    "fields.tsv": ("config", "modapi", "schema", "fields.tsv"),
    "constraints.tsv": ("config", "modapi", "schema", "constraints.tsv"),
}


def _from_archive(name):
    loader = globals().get("__loader__")
    if loader is None or not hasattr(loader, "get_data"):
        return None
    try:
        return loader.get_data(os.path.join(HERE, "data", name))
    except OSError:
        return None


def locate(name):
    """the file's path on disk, or None (inside an archive)"""
    env = os.environ.get("ORPHEUS_MODS_DATA")
    if env and os.path.isfile(os.path.join(env, name)):
        return os.path.join(env, name)
    local = os.path.join(HERE, "data", name)
    if os.path.isfile(local):
        return local
    repo = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
    path = os.path.join(repo, *REPO_FILES[name])
    if os.path.isfile(path):
        return path
    return None


def read(name):
    path = locate(name)
    if path is not None:
        with open(path, "rb") as fh:
            return fh.read()
    data = _from_archive(name)
    if data is None:
        raise FileNotFoundError("orpheus-mods: %s is missing (config/modapi in a checkout, data/ in the bundled tool)" % name)
    return data


def describe(name):
    path = locate(name)
    return "bundled" if path is None else ("bundled" if path.startswith(os.path.join(HERE, "data")) else "checkout")
