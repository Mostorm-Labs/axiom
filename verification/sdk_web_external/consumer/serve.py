"""Compatibility entry point for existing local launch commands."""
from pathlib import Path
import runpy

if __name__ == '__main__':
    runpy.run_path(str(Path(__file__).resolve().parents[3] / 'demos/web/serve.py'), run_name='__main__')
