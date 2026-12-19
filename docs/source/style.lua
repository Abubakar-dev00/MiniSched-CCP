-- Pandoc filter: bold table headers, boxed code blocks, ::: key "Title" callouts.
function Table(t)
  for _, row in ipairs(t.head.rows) do
    for _, cell in ipairs(row.cells) do
      cell.contents = pandoc.walk_block(pandoc.Div(cell.contents), {
        Plain = function(p) return pandoc.Plain({pandoc.Strong(p.content)}) end
      }).content
    end
  end
  return t
end

function CodeBlock(cb)
  return {
    pandoc.RawBlock('latex', '\\begin{codebox}'),
    cb,
    pandoc.RawBlock('latex', '\\end{codebox}')
  }
end

function Div(d)
  if d.classes:includes('key') then
    local title = d.attributes['title'] or 'Key point'
    local out = {pandoc.RawBlock('latex', '\\begin{keybox}{' .. title .. '}')}
    for _, b in ipairs(d.content) do table.insert(out, b) end
    table.insert(out, pandoc.RawBlock('latex', '\\end{keybox}'))
    return out
  end
end
