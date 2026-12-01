@echo off
python -c "import sys; sys.path.append('D:/share/htdocs/llm'); sys.argv = ['rpgmaker_tracker'] + sys.argv[1:]; import runpy; runpy.run_module('rpgmaker_tracker.cli', run_name='__main__')" %*
