"""Where the tools find the checkout that they work on, and where they keep everything they make."""
import os
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
OWN = TOOLS.parents[1]  # the checkout that holds these tools
SRC = Path(os.environ.get('SP64_SRC') or OWN).resolve()  # the checkout to build and play
WORK = Path(os.environ.get('SP64_WORK') or Path.home() / 'sp64-headless').resolve()
OUT = Path(os.environ.get('SP64_OUT') or WORK).resolve()  # what belongs to one checkout: build, database, runs
