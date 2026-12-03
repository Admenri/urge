# Ruby IOStream

`IOStream` 是 URGE 导出给 Ruby 的二进制流。每次打开都得到一个独立的流，读写位置互不影响。引擎现有的资源加载接口不变。

```ruby
if IOStream.exist?("Data/payload.bin")
  input = IOStream.from_file("Data/payload.bin")
  begin
    header = input.read(16)
    puts input.tell
  ensure
    input.close
  end
end

buffer = IOStream.from_memory("\x00\xff".b)
buffer.seek(0, IOStream::SEEK_END)
buffer.write("\x01".b)
buffer.seek(0, IOStream::SEEK_SET)
buffer.read # => "\x00\xFF\x01".b
buffer.close
```

- `IOStream.exist?(filename)` 只判断文件，不把目录算作文件。相对路径优先查 PhysFS（包括已挂载的归档），找不到才查当前工作目录。绝对路径直接查本地文件系统。
- `IOStream.from_file(filename, mode = "rb")`：`"rb"` 按上述规则只读打开；`"wb"` 创建或截断文件并以只写模式打开。相对写入只走 PhysFS 写目录，不改动归档；如果归档仍优先，同名的相对读取可能继续读到归档里的版本。
- `IOStream.from_memory(data = "")` 使用 Ruby 字符串的字节副本，初始位置为 0。内存流可读写，写到末尾时自动扩展；写入不改变原字符串。
- `read(length = -1)` 返回 `ASCII-8BIT` 字符串。省略长度或传 `-1` 读到末尾；有长度时最多读该数量的字节，到末尾后返回空字符串。
- `write(data)` 返回写入的字节数。`seek(offset, whence = IOStream::SEEK_SET)` 返回新的字节位置，允许定位到末尾但不能超出流的范围。`whence` 可用 `IOStream::SEEK_SET`（流开头）、`IOStream::SEEK_CUR`（当前位置）、`IOStream::SEEK_END`（流末尾）；值与 Ruby 自带的 `IO::SEEK_*` 相同。`tell` 返回当前位置，`length` 返回总字节数。
- `flush` 刷新待写数据。`close` 可重复调用，`closed?` 检查是否已关闭；未关闭的流会在 Ruby 回收它时释放。打开失败、读写方向不正确或操作已关闭的流会抛出 `IOError`。
