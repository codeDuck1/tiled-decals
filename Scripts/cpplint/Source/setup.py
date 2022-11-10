#setup.py
from distutils.core import setup
import py2exe, sys, os

setup(
    options = {'py2exe' : {'bundle_files' : 1, 'excludes' : ['winreg', '_sysconfigdata']}},
    console = ['cpplint.py'],
    zipfile = None
)