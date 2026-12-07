"""Validate saved Black Swan LODs, shader cost and public dependencies."""
from pathlib import Path
import sys

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_black_swan import payload,SOURCE,ROOT
from validate_sho_inn import validate_building


def validate():
    report=validate_building(payload,SOURCE,ROOT,'Black Swan','ShoBlackSwan')
    print('BLACK_SWAN_VALIDATED',report['source_revision'],len(report['meshes']),'meshes',report['packages'],'public packages')
    return report


if __name__=='__main__':validate()
