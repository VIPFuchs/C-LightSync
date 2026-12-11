"""Project launcher preserving the Windows SUBST alias in IDF child Python processes."""
import os
import runpy
from esphome.espidf import toolchain
_original_env = toolchain._get_idf_env
def _project_env(version=None):
    env = _original_env(version).copy()
    env['PYTHONPATH'] = 'L:/scripts/path-shim'
    env['CROWN_PROJECT_ALIAS'] = 'L:'
    return env
toolchain._get_idf_env = _project_env
runpy.run_module('esphome', run_name='__main__')
