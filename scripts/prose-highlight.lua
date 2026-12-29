-- Draws a block of colour behind every sentence prose_authorship.py marks, in LuaLaTeX.
-- A mark is an attribute, so it survives formulas, citations and line breaks, and moves no text.
-- The attribute's value is an index into COLOURS.
local COLOURS = { "1 0.93 0.35", "0.68 0.87 1" } -- 1: Claude's, 2: unconfirmed
local HEIGHT, DEPTH = 8.2 * 65536, 2.8 * 65536 -- of a block on an ordinary line, in sp
local BP = 65781.76 -- sp in a PDF unit

local mark = luatexbase.registernumber("prosemark")
local HLIST, VLIST = node.id("hlist"), node.id("vlist")
local SPACING = {}
for _, name in ipairs { "glue", "kern", "penalty", "whatsit" } do SPACING[node.id(name)] = true end

local function block(box, first, last, colour)
  local width, height, depth =
    node.dimensions(box.glue_set, box.glue_sign, box.glue_order, first, last.next)
  if width <= 0 then return end
  height, depth = math.max(height, HEIGHT), math.max(depth, DEPTH)
  local literal = node.new("whatsit", "pdf_literal")
  literal.mode = 0
  literal.data = string.format("q %s rg -0.8 %.3f %.3f %.3f re f Q",
    COLOURS[colour], -depth / BP, width / BP + 1.6, (height + depth) / BP)
  box.head = node.insert_before(box.head, first, literal)
end

local function paint(box)
  local runs, run = {}, nil
  for n in node.traverse(box.head) do
    local colour = box.id == HLIST and node.has_attribute(n, mark)
    if not colour then
      run = nil
      if n.id == HLIST or n.id == VLIST then paint(n) end
    elseif not SPACING[n.id] then
      -- Space only counts between two marked nodes, never at the end of a line.
      if run and run.colour == colour then
        run.last = n
      else
        run = { first = n, last = n, colour = colour }
        runs[#runs + 1] = run
      end
    end
  end
  for _, r in ipairs(runs) do block(box, r.first, r.last, r.colour) end
end

luatexbase.add_to_callback("pre_shipout_filter", function(head)
  for n in node.traverse(head) do
    if n.id == HLIST or n.id == VLIST then paint(n) end
  end
  return true
end, "prose-highlight")
