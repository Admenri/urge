# Public Ruby GPU regressions.
$results = []
$buffers = []
WHOLE_MAP_SIZE = 0xffffffffffffffff
PAYLOAD = "\xff\x00\x80abcde".b * 2

def assert(value, message)
  raise message unless value
end

def check(name)
  yield
  $results << "PASS #{name}"
rescue StandardError => error
  $results << "FAIL #{name}: #{error.class}: #{error.message}"
ensure
  File.write('gpu-results.txt', $results.join("\n") + "\n")
end

def expect_gpu_error
  begin
    yield
  rescue RGSSError
    return
  end
  raise 'expected RGSSError'
end

def read_invalid_image
  Image.from_dump('not an image')
end

check('Ruby stack trace includes the caller of a failing native binding') do
  begin
    read_invalid_image
    raise 'invalid image was accepted'
  rescue RGSSError => error
    frame = error.backtrace_locations.find { |location| location.base_label == 'read_invalid_image' }
    assert(frame && frame.lineno > 0 && !frame.path.empty?, 'missing Ruby source location')
  end
end

def expect_range_error
  begin
    yield
  rescue RangeError
    return
  end
  raise 'expected RangeError'
end

def buffer(size = 16, usage = GPU::MAP_READ | GPU::COPY_DST, mapped = false)
  desc = GPUBufferDescriptor.new
  desc.size = size
  desc.usage = usage
  desc.mapped_at_creation = mapped
  result = GPU.create_buffer(desc)
  $buffers << result
  result
end

check('uint32 attributes preserve the full unsigned range') do
  view = GPUTextureViewDescriptor.new
  assert(view.mip_level_count == 0xffffffff, 'mip count was narrowed to int32')
  assert(view.array_layer_count == 0xffffffff, 'array count was narrowed to int32')
  view.mip_level_count = 0xffffffff
  view.array_layer_count = 0x80000000
  assert(view.mip_level_count == 0xffffffff && view.array_layer_count == 0x80000000, 'unsigned attribute roundtrip')
  expect_range_error { view.mip_level_count = -1 }
  expect_range_error { view.mip_level_count = 1 << 32 }
  assert(view.mip_level_count == 0xffffffff, 'rejected assignment changed the attribute')
end

check('GPUBuffer properties are exported read-only') do
  b = buffer
  assert(b.respond_to?(:usage) && b.respond_to?(:map_state), 'missing getters')
  assert(!b.respond_to?(:usage=) && !b.respond_to?(:map_state=), 'read-only property has a writer')
  assert(b.usage == GPU::MAP_READ | GPU::COPY_DST, 'usage getter changed')
end

check('vertex slots reject overflow before vector allocation') do
  d = GPURenderPipelineDescriptor.new
  [0xffffffff, 1 << 30].each do |slot|
    expect_gpu_error { d.set_vertex_buffer(slot, 0) }
    expect_gpu_error { d.add_vertex_attribute(slot, 0, GPU::VERTEX_FORMAT_FLOAT32, 0) }
  end
  expect_gpu_error { d.add_vertex_attribute(0, 0xffffffff, GPU::VERTEX_FORMAT_FLOAT32, 0) }
  d.set_vertex_buffer(0, 4)
  d.add_vertex_attribute(0, 0, GPU::VERTEX_FORMAT_FLOAT32, 0)
end

check('color slots reject overflow before vector allocation') do
  d = GPURenderPipelineDescriptor.new
  [0xffffffff, 1 << 30].each do |index|
    expect_gpu_error { d.set_color_blend(index, 1, 2, 1) }
  end
  d.add_color_target(GPU::TEXTURE_FORMAT_RGBA8_UNORM)
  d.set_color_blend(0, 1, 2, 1)
end

check('descriptor attachment and attribute counts are bounded') do
  d = GPURenderPipelineDescriptor.new
  stopped = false
  64.times do
    begin
      d.add_color_target(GPU::TEXTURE_FORMAT_RGBA8_UNORM)
    rescue RGSSError
      stopped = true
      break
    end
  end
  assert(stopped, 'unbounded color target list')
  d = GPURenderPipelineDescriptor.new
  stopped = false
  64.times do
    begin
      d.add_vertex_attribute(0, 0, GPU::VERTEX_FORMAT_FLOAT32, 0)
    rescue RGSSError
      stopped = true
      break
    end
  end
  assert(stopped, 'unbounded vertex attribute list')
end

check('synchronous read flushes queued writes and returns binary data') do
  b = buffer
  GPU.queue.write_buffer(b, 0, PAYLOAD)
  actual = b.read(0, 16)  # No explicit submit before the read.
  assert(actual == PAYLOAD, "read returned stale bytes: #{actual.bytes.inspect}")
  assert(actual.encoding == Encoding::BINARY && actual.valid_encoding?, 'buffer read is tagged as text')
  assert(b.read(0, 16) == PAYLOAD, 'repeat automatic map/read')
end

check('whole-map sentinel is normalized to the remaining buffer length') do
  b = buffer
  GPU.queue.write_buffer(b, 0, PAYLOAD)
  assert(b.read(0, WHOLE_MAP_SIZE) == PAYLOAD, 'whole-buffer length not normalized')
  assert(b.read(8, WHOLE_MAP_SIZE) == PAYLOAD.byteslice(8, 8), 'remaining-buffer length not normalized')
  assert(b.read(16, WHOLE_MAP_SIZE).empty?, 'empty suffix should not map or allocate')
end

check('explicit mappings are reused without overlapping range acquisition') do
  b = buffer
  GPU.queue.write_buffer(b, 0, PAYLOAD)
  assert(b.map_async(GPU::MAP_READ, 0, WHOLE_MAP_SIZE), 'explicit mapping failed')
  2.times do
    assert(b.read(0, 8) == PAYLOAD.byteslice(0, 8), 'first mapped subrange')
    assert(b.read(8, 8) == PAYLOAD.byteslice(8, 8), 'second mapped subrange')
  end
  expect_gpu_error { b.map_async(GPU::MAP_READ, 0, 16) }
  assert(b.read(0, 16) == PAYLOAD, 'failed remap destroyed the active mapping')
  b.unmap
  assert(b.map_async(GPU::MAP_READ, 8, 8), 'remap after unmap failed')
  expect_gpu_error { b.read(0, 8) }
  assert(b.read(8, WHOLE_MAP_SIZE) == PAYLOAD.byteslice(8, 8), 'partial mapping did not survive rejected read')
  b.unmap
end

check('mapped-at-creation reads need no MAP_READ usage or second mapping') do
  b = buffer(8, GPU::COPY_SRC, true)
  2.times { assert(b.read(0, 8) == "\x00".b * 8, 'initial mapping read') }
  expect_gpu_error { b.map_async(GPU::MAP_READ, 0, 8) }
  b.unmap
end

check('mapping bounds and alignment reject invalid input') do
  b = buffer
  [[1 << 32, 8], [0, (1 << 32) + 8], [WHOLE_MAP_SIZE, 8], [8, 16], [4, 4], [0, 3]].each do |offset, size|
    expect_gpu_error { b.read(offset, size) }
    expect_gpu_error { b.map_async(GPU::MAP_READ, offset, size) }
  end
  assert(b.read(0, 0).empty?, 'empty read')
end

check('invalid map modes and usage fail before entering the C API') do
  b = buffer
  [0, 3, 0xffffffff].each { |mode| expect_gpu_error { b.map_async(mode, 0, 8) } }
  expect_gpu_error { b.map_async(GPU::MAP_WRITE, 0, 8) }
  b = buffer(8, GPU::COPY_SRC)
  expect_gpu_error { b.read(0, 8) }
end

check('mapped writes reach the GPU and map_state follows unmap') do
  # WebGPU BufferMapState: Unmapped = 1, Mapped = 3.
  src = buffer(16, GPU::MAP_WRITE | GPU::COPY_SRC)
  assert(src.map_state == 1, 'new buffer was not unmapped')
  assert(src.map_async(GPU::MAP_WRITE, 0, 16), 'write mapping failed')
  assert(src.map_state == 3, 'map_state did not report the active mapping')
  src.write(8, PAYLOAD.byteslice(8, 8))
  assert(src.map_state == 3, 'write did not preserve the explicit mapping')
  src.unmap
  assert(src.map_state == 1, 'map_state did not update after unmap')
  src.write(0, PAYLOAD.byteslice(0, 8))
  assert(src.map_state == 1, 'temporary write mapping was not released')

  dst = buffer
  encoder = GPU.create_command_encoder
  encoder.copy_buffer_to_buffer(src, 0, dst, 0, 16)
  GPU.queue.submit(encoder.finish)
  assert(dst.read(0, 16) == PAYLOAD, 'mapped write data did not reach the GPU')
end

check('writes reject invalid ranges and read-only mappings') do
  b = buffer
  expect_gpu_error { b.write(1 << 32, '12345678'.b) }
  assert(b.map_async(GPU::MAP_READ, 0, 16), 'read-only mapping')
  expect_gpu_error { b.write(0, '12345678'.b) }
  b.unmap
end

check('destroy and unmap invalidate cached mapping data') do
  b = buffer
  assert(b.map_async(GPU::MAP_READ, 0, 16), 'mapping before destroy')
  b.read(0, 8)
  b.destroy
  expect_gpu_error { b.read(0, 8) }
  expect_gpu_error { b.map_async(GPU::MAP_READ, 0, 8) }
  b.unmap
  b.destroy
end

check('uncaptured WebGPU validation errors do not terminate Ruby') do
  desc = GPUBufferDescriptor.new
  desc.size = 8
  desc.usage = 0
  # Empty usage is a synchronous device validation error. Merely recording an
  # invalid copy command would defer validation until encoder finish/submit.
  GPU.create_buffer(desc)
  File.write('validation-recovered.txt', 'Ruby continued after GPU validation')
end

check('incremental bitmap batches preserve draw order without Graphics.update') do
  source = Bitmap.new(1, 1)
  target = Bitmap.new(2, 1)
  rect = Rect.new(0, 0, 1, 1)
  green = Color.new(0, 255, 0)
  red = Color.new(255, 0, 0)
  1023.times { source.fill_rect(rect, green) }
  target.blt(0, 0, source, rect)
  source.fill_rect(rect, red)
  target.blt(1, 0, source, rect)
  left = target.get_pixel(0, 0)
  right = target.get_pixel(1, 0)
  assert(left.red == 0 && left.green == 255 && right.red == 255 && right.green == 0,
         'pending blits rendered out of order')
ensure
  target.dispose if target
  source.dispose if source
end

check('legacy bitmap blits ignore a disposed source and reject a disposed target') do
  source = Bitmap.new(1, 1)
  target = Bitmap.new(1, 1)
  rect = source.rect
  source.fill_rect(rect, Color.new(255, 0, 0))
  target.fill_rect(rect, Color.new(0, 255, 0))
  source.dispose
  assert(target.blt(0, 0, source, rect).nil?, 'blt return value')
  assert(target.stretch_blt(rect, source, rect).nil?, 'stretch_blt return value')
  pixel = target.get_pixel(0, 0)
  assert(pixel.red == 0 && pixel.green == 255, 'disposed source modified the target')

  target.dispose
  expect_gpu_error { target.blt(0, 0, source, rect) }
  expect_gpu_error { target.stretch_blt(rect, source, rect) }
ensure
  target.dispose if target
  source.dispose if source
end

check('bitmap binding validates before conversion and rechecks after callbacks') do
  bitmap = Bitmap.new(32, 24)
  malformed_text = Object.new
  malformed_text.define_singleton_method(:to_s) { raise 'unexpected text conversion' }
  begin
    bitmap.draw_text(nil, malformed_text)
    raise 'invalid rectangle was accepted'
  rescue TypeError, ArgumentError
  end

  disposing_text = Object.new
  disposing_text.define_singleton_method(:to_s) do
    bitmap.dispose
    GC.compact
    'test'
  end
  expect_gpu_error { bitmap.text_size(disposing_text) }
  expect_gpu_error { bitmap.text_size(malformed_text) }
  begin
    bitmap.text_size
    raise 'text_size accepted invalid arity'
  rescue ArgumentError
  end
ensure
  bitmap.dispose if bitmap
end

class CopyCacheBitmap < Bitmap
end

class CopyCacheWindow < Window
  def initialize_copy(_source)
  end
end

def window_with_reinitialized_copy
  window = CopyCacheWindow.new
  window.contents = CopyCacheBitmap.new(8, 8)
  window.contents.instance_variable_set(:@identity, 37)
  window.dup.send(:initialize)
  window
end

check('reinitializing a Window copy keeps the original contents wrapper alive') do
  window = window_with_reinitialized_copy
  GC.compact
  GC.start
  contents = window.contents
  assert(contents.class == CopyCacheBitmap && contents.instance_variable_get(:@identity) == 37,
         'copy initialization cleared the original cache')
ensure
  window.dispose if window
end

check('bitmap transition validates a mapping only when it draws transition frames') do
  mapping = Bitmap.new(1, 1)
  mapping.dispose
  frame = Graphics.frame_count
  Graphics.brightness = 32
  assert(Graphics.transition_bitmap(1, mapping).nil?, 'unfrozen transition return value')
  assert(Graphics.frame_count == frame && Graphics.brightness == 32, 'unfrozen transition changed state')

  Graphics.freeze
  expect_gpu_error { Graphics.transition_bitmap(1, mapping) }
  assert(Graphics.frame_count == frame && Graphics.brightness == 32, 'failed transition changed state')
  assert(Graphics.transition_bitmap(0, mapping).nil?, 'zero-frame transition return value')
  assert(Graphics.frame_count == frame && Graphics.brightness == 255, 'zero-frame transition presented a frame or kept the dark tint')
  assert(Graphics.transition_bitmap(1, mapping).nil?, 'zero-frame transition did not unfreeze')
ensure
  Graphics.transition(0)
  Graphics.brightness = 255
end

check('scene ownership cycle rejection is independent of assignment order') do
  skeleton = Skeleton3D.new
  skeleton.set_bones([-1], [0.0] * 16)
  bone = skeleton.bone_at(0)
  mesh = Mesh3D.new
  renderer = MeshRenderer3D.new

  mesh.skeleton = skeleton
  renderer.mesh = mesh
  bone.add_child(renderer)
  assert(renderer.parent.nil?, 'bone kept a child which owns its skeleton')

  mesh.skeleton = nil
  bone.add_child(renderer)
  assert(renderer.parent.equal?(bone), 'acyclic reparent was rejected')
  mesh.skeleton = skeleton
  assert(mesh.skeleton.nil?, 'mesh kept a skeleton which owns its renderer')

  renderer.mesh = nil
  mesh.skeleton = skeleton
  assert(mesh.skeleton.equal?(skeleton), 'acyclic skeleton assignment was rejected')
  renderer.mesh = mesh
  assert(renderer.mesh.nil?, 'renderer kept a mesh which owns its bone')
end

check('shadow outputs survive disabling their producer and release on rename or removal') do
  graph = RenderGraph3D.new
  graph.shadow_size = 16
  world = World3D.new(0, 0, 16, 16)
  world.scene = Scene3D.new
  world.camera = Camera3D.new
  world.graph = graph
  pass = graph.add_pass('depth')
  pass.depth_only = true
  pass.colors = ['first_shadow']
  Graphics.update
  first_shadow = graph.get_texture('first_shadow')
  assert(first_shadow.width == 16, 'live shadow target missing')

  pass.enabled = false
  Graphics.update
  assert(graph.get_texture('first_shadow').equal?(first_shadow), 'disabled producer lost its shadow target')

  pass.colors = ['next_shadow']
  expect_gpu_error { graph.get_texture('first_shadow') }
  pass.enabled = true
  Graphics.update
  assert(graph.get_texture('next_shadow').width == 16, 'renamed shadow target missing')

  pass.enabled = false
  graph.remove_pass('depth')
  expect_gpu_error { graph.get_texture('next_shadow') }
ensure
  world.dispose if world
end

if File.directory?('codecs')
  Dir.glob('codecs/sample.*').each do |path|
    check("Image reads #{path} and writes PNG") do
      image = Image.new(path)
      assert([image.width, image.height] == [23, 42], 'wrong image dimensions')
      image.save_file('roundtrip.png')
      copy = Image.new('roundtrip.png')
      assert(copy.to_dump == image.to_dump, 'PNG round trip changed pixels')
    ensure
      copy.dispose if copy
      image.dispose if image
    end
  end

  Dir.glob('codecs/rgbrgb.*').each do |path|
    check("Animation reads #{path}") do
      animation = Animation.new(path)
      assert(animation.count == 6 && animation.delays.all?(&:positive?), 'lost animation frames or timing')
      frame = animation.frame(0)
      assert(frame.get_pixel(0, 0).red > 240, 'expected a red first frame')
    ensure
      frame.dispose if frame
      animation.dispose if animation
    end
  end
end

check('Image Marshal shares its binary PNG format with Bitmap') do
  image = Image.new(3, 2)
  image.set_pixel(1, 0, Color.new(71, 39, 205, 127))
  image.set_pixel(0, 1, Color.new(23, 45, 67, 0))
  png = image._dump(-1)
  assert(png.encoding == Encoding::BINARY && png.start_with?("\x89PNG".b), 'invalid image payload')
  assert(png == image.to_dump, 'Image dump formats differ')
  copy = Marshal.load(Marshal.dump(image))
  assert(copy.width == 3 && copy.height == 2, 'wrong image dimensions')
  assert(copy.get_pixel(1, 0) == image.get_pixel(1, 0), 'changed translucent image pixel')
  assert(copy.get_pixel(0, 1) == image.get_pixel(0, 1), 'lost transparent RGB')
  bitmap = Bitmap._load(png)
  cpu = bitmap.to_image
  assert(bitmap._dump(-1) == cpu._dump(-1), 'Bitmap did not use the Image payload')
  expect_gpu_error { Image._load('') }
  expect_gpu_error { Image._load(png[0, 12]) }
  image.dispose
  expect_gpu_error { Marshal.dump(image) }
ensure
  image.dispose if image
  copy.dispose if copy
  bitmap.dispose if bitmap
  cpu.dispose if cpu
end

check('Bitmap Marshal preserves pending draws, alpha and shared references') do
  bitmap = Bitmap.new(3, 2)
  bitmap.set_pixel(0, 0, Color.new(255, 0, 0))
  bitmap.set_pixel(2, 1, Color.new(71, 39, 205, 127))
  bytes = Marshal.dump([bitmap, bitmap])
  pixel = bitmap.get_pixel(2, 1)
  bitmap.dispose
  expect_gpu_error { Marshal.dump(bitmap) }

  copy, same = Marshal.load(bytes)
  assert(copy.equal?(same), 'lost shared bitmap reference')
  assert(copy.width == 3 && copy.height == 2, 'wrong bitmap dimensions')
  assert(copy.get_pixel(0, 0).red == 255 && copy.get_pixel(1, 0).alpha == 0, 'bad opaque or clear pixel')
  assert(pixel.alpha == 127 && copy.get_pixel(2, 1) == pixel, 'changed translucent pixel')

  raw = copy._dump(-1)
  assert(raw.encoding == Encoding::BINARY, 'bitmap payload must be binary')
  expect_gpu_error { Bitmap._load('') }
  expect_gpu_error { Bitmap._load(raw[0, 12]) }
ensure
  bitmap.dispose if bitmap
  copy.dispose if copy
end

check('Bitmap Marshal ignores script overrides without blocking class extensions') do
  bitmap = Bitmap.new(2, 1)
  bitmap.set_pixel(1, 0, Color.new(0, 255, 0))
  raw = bitmap._dump(-1)
  bytes = Marshal.dump(bitmap)
  bitmap.font.size = 24
  bitmap.instance_variable_set(:@callback, proc {})
  assert(Marshal.dump(bitmap) == bytes, 'Ruby state leaked into native bitmap payload')
  class Image
    def _dump(depth) = raise('script Image#_dump')
    def self._load(data) = raise('script Image._load')
  end
  class Bitmap
    def _dump(depth) = raise('script _dump')
    def self._load(data) = raise('script _load')
    def marshal_dump = raise('script marshal_dump')
    def marshal_load(data) = raise('script marshal_load')
    def extension_method = :ok
  end

  assert(bitmap.extension_method == :ok, 'ordinary methods blocked')
  assert(bitmap._dump(-1) == raw, 'direct _dump changed')
  direct = Bitmap._load(raw)
  assert(direct.get_pixel(1, 0).green == 255, 'direct _load changed')
  assert(Marshal.dump(bitmap) == bytes, 'class override changed bytes')
  bitmap.define_singleton_method(:marshal_dump) { raise 'singleton marshal_dump' }
  bitmap.define_singleton_method(:_dump) { |_| raise 'singleton _dump' }
  Bitmap.singleton_class.prepend(Module.new { def _load(data) = raise('prepended _load') })
  copy = Marshal.load(Marshal.dump(bitmap))
  assert(copy.get_pixel(1, 0).green == 255, 'native round trip failed')
  child = CopyCacheBitmap.new(1, 1)
  loaded_child = Marshal.load(Marshal.dump(child))
  assert(loaded_child.class == CopyCacheBitmap, 'lost bitmap subclass')
  assert(Marshal.load(Marshal.dump(Rect.new(1, 2, 3, 4))).width == 3, 'unrelated Marshal hook failed')
ensure
  loaded_child.dispose if loaded_child
  child.dispose if child
  bitmap.dispose if bitmap
  direct.dispose if direct
  copy.dispose if copy
end

$buffers.each(&:destroy)
$results << 'ALL_OK' unless $results.any? { |line| line.start_with?('FAIL') }
File.write('gpu-results.txt', $results.join("\n") + "\n")
exit
