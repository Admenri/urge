# Run with an isolated clipboard. RGSS3 map events call the IME from a Fiber.
def check(value, label)
  raise "text input: #{label}" unless value
end

def exercise_input(*args)
  TextInput.clear
  check(TextInput.enable(*args) && TextInput.active?, 'enable')
  Fiber.yield
  check(TextInput.disable && !TextInput.active?, 'disable')
end

event = Fiber.new do
  exercise_input
  check(URGE::Clipboard.set_text('测试'), 'write text')
  check(URGE::Clipboard.has_text? && URGE.clipboard == '测试', 'read text')
  nested = Fiber.new { exercise_input(Rect.new(10, 20, 100, 30)) }
  while nested.alive?
    nested.resume
    Fiber.yield
  end
  5.times do
    check(TextInput.enable && TextInput.disable, 'cancel pending show')
  end
end

while event.alive?
  event.resume
  30.times { Graphics.update }
end
check(!TextInput.active?, 'inactive')
File.write('ime-results.txt', 'PASS')
exit
