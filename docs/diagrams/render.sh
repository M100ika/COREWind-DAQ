#!/usr/bin/env bash
# Regenerate every diagram in docs/diagrams as SVG.
#
# Requirements:
#   - Java 11+ and plantuml.jar  -> export PLANTUML_JAR=/path/to/plantuml.jar
#   - Graphviz (dot), used by PlantUML for layout
#   - Python 3 with packages from requirements.txt -> optional PYTHON=/path/to/python
set -euo pipefail
cd "$(dirname "$0")"

if [[ -z "${PLANTUML_JAR:-}" || ! -f "${PLANTUML_JAR}" ]]; then
  echo "error: set PLANTUML_JAR to the path of plantuml.jar" >&2
  exit 1
fi

java -jar "${PLANTUML_JAR}" -charset UTF-8 -tsvg ./*.puml
"${PYTHON:-python3}" schematics.py
