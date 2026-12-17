# Run only with an isolated clipboard. This test replaces its contents.
def check(condition, label)
  raise "clipboard: #{label}" unless condition
end

check(!Object.const_defined?(:Clipboard, false), 'unexpected top-level Clipboard')
check(URGE::Clipboard.name == 'URGE::Clipboard', 'module namespace')
text = "URGE 剪贴板 🎨"
check(URGE::Clipboard.set_text(text), 'write text')
check(URGE::Clipboard.has_text? && URGE::Clipboard.get_text == text, 'UTF-8 read')
check(!URGE::Clipboard.has_image? && URGE::Clipboard.get_image.nil?, 'no image')
check(URGE.clipboard == text, 'legacy text reader')
check(URGE::Clipboard.set_text(''), 'clear text')
check(!URGE::Clipboard.has_text? && URGE::Clipboard.get_text.nil?, 'empty text')
check(URGE.clipboard == '', 'legacy empty string')

bitmap = Bitmap.new(1, 1)
begin
  URGE::Clipboard.set_image(bitmap)
  raise 'accepted a Bitmap'
rescue TypeError
ensure
  bitmap.dispose
end
image = Image.new(3, 2)
image.set_pixel(2, 1, Color.new(255, 0, 0, 128))
check(URGE::Clipboard.set_text(text), 'prior text')
check(URGE::Clipboard.set_image(image), 'write image')
image.clear
image.dispose
GC.start
check(!URGE::Clipboard.has_text? && URGE::Clipboard.get_text.nil?, 'no text')
check(URGE::Clipboard.has_image?, 'image present')
if RUBY_PLATFORM.match?(/mswin|mingw/)
  available = Win32API.new('user32', 'IsClipboardFormatAvailable', 'I', 'I')
  register = Win32API.new('user32', 'RegisterClipboardFormatA', 'P', 'I')
  check(available.call(register.call("PNG\0")) != 0, 'registered PNG')
  check(available.call(8) != 0, 'CF_DIB for bitmap readers')
  rtf = register.call("Rich Text Format\0")
  check(available.call(rtf) != 0, 'embedded picture for rich text editors')
end
copy = URGE::Clipboard.get_image
check(copy.is_a?(Image) && copy.width == 3 && copy.height == 2, 'image dimensions')
check(copy.get_pixel(2, 1) == Color.new(255, 0, 0, 128), 'image snapshot')
copy.dispose
other = URGE::Clipboard.get_image
check(other.get_pixel(2, 1).alpha == 128, 'independent image')
other.dispose
URGE.clipboard = text
check(!URGE::Clipboard.has_image? && URGE::Clipboard.get_image.nil?, 'replace image')
check(URGE::Clipboard.get_text == text, 'legacy text writer')
puts 'CLIPBOARD_PASS'
File.write('clipboard-results.txt', 'PASS')
exit
