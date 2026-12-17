# Run in a fresh engine process. Never invoke a native function with a fake ABI.
def expect_argument_error
  yield
  raise 'invalid signature or arity accepted'
rescue ArgumentError
end

# These calls also exercise the native backend on Windows.
%w[N n L l I i].each do |result|
  get_error = Win32API.new('kernel32', 'GetLastError', ' 0 ', result)
  raise result unless get_error.call.is_a?(Integer)
end
['V', 'v', '0', '', " \t", nil].each do |result|
  set_error = Win32API.new('kernel32', 'SetLastError', [' i '], result)
  raise result.inspect unless set_error.Call(123) == 0
end
if Win32API.supported?('msvcrt', 'strcpy')
  %w[S s P p].each do |code|
    buffer = "\0" * 8
    copy = Win32API.new('msvcrt', 'strcpy', [" #{code}", "s "], " #{code} ", :cdecl)
    raise code unless copy.call(buffer, "abc\0") == 'abc' && buffer.start_with?("abc\0")
  end
end

unless RUBY_PLATFORM.match?(/mswin|mingw/)
  read = Win32API.new('kernel32', 'GetLastError', nil, 'L')
  Win32API.new('kernel32', 'SetLastError', ' 0 i V ', '').call(37)
  raise 'wrong numeric argument' unless read.call == 37

  # Unknown DLLs are no-ops on the shim. Separators must not consume slots.
  api = Win32API.new('fixture', 'PngSaveA', 'p n i i', 'i')
  raise 'spaced signature' unless api.call('x', 0, 1, 2) == 0
  expect_argument_error { api.call('x', 0, 1) }
  mixed = Win32API.new('fixture', 'mixed', " \tS n\ri\nl 0 v ", 's')
  raise 'mixed signature' unless mixed.call(nil, 1, 2, 3) == ''
  Win32API.new('fixture', 'limit', ' i ' * 32, '').call(*([0] * 32))
  expect_argument_error { Win32API.new('fixture', 'limit', ' i ' * 33, '') }
  expect_argument_error { Win32API.new('fixture', 'bad', 'p ? i', 'i') }
  expect_argument_error { Win32API.new('fixture', 'bad', ['p i'], 'i') }
  expect_argument_error { Win32API.new('fixture', 'bad', nil, 'i p') }
  expect_argument_error { Win32API.new('kernel32', 'GetLastError', ' i ', 'i') }
end
File.write('win32api-results.txt', 'PASS')
exit
