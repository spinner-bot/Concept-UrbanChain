"""Run the 011 scenarios with the new named fallback in the two desktop assertions."""
from pathlib import Path
import sys

previous = Path(__file__).resolve().parent.parent / '011-城市库查找与继续工作/verify_library.py'
script = previous.read_text()
old = 'expect(resume).to_have_text("打开示例城市")'
new = 'expect(resume).to_have_text("打开「" + cards.first.locator(".city-title strong").inner_text() + "」")'
assert script.count(old) == 2
exec(compile(script.replace(old,new), str(previous), 'exec'),dict(__name__='__main__',__file__=str(previous)))
