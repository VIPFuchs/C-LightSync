"""Keep this project's SUBST alias when Python tools canonicalize Windows paths.
Only enabled by CROWN_PROJECT_ALIAS; unrelated paths keep normal semantics.
"""
import os
if os.name == 'nt' and os.environ.get('CROWN_PROJECT_ALIAS'):
    _realpath = os.path.realpath
    _getcwd = os.getcwd
    _alias = os.environ['CROWN_PROJECT_ALIAS'].rstrip('\\/')
    _physical = _realpath(_alias + '\\').rstrip('\\/')
    def _remap(path):
        if isinstance(path, str) and (path.lower() == _physical.lower() or path.lower().startswith(_physical.lower() + '\\')):
            return _alias + path[len(_physical):]
        return path
    def _project_realpath(path, *args, **kwargs):
        return _remap(_realpath(path, *args, **kwargs))
    os.path.realpath = _project_realpath
    os.getcwd = lambda: _remap(_getcwd())
