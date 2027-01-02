#include "flat_native.h"
#include "flat_native_mods.h"
#include "flat_native_util.h"
#include "fgir.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *mod;
    const char *func;
    const char *name;
    const char *sig;
} NativeMeta;

#define META(m, f) \
    { (m), (f), m "." f, NULL }
#define META_SIG(m, f, s) \
    { (m), (f), m "." f, (s) }

static const NativeMeta NATIVES[FLAT_NATIVE_COUNT] = {
    META_SIG("io", "outln", "io.outln(expr?)"),
    META_SIG("io", "out", "io.out(expr)"),
    META_SIG("io", "outvar", "io.outvar(name)"),
    META_SIG("io", "in", "io.in(prompt?)"),
    META_SIG("io", "inln", "io.inln(prompt?)"),
    META_SIG("io", "in_num", "io.in_num(prompt?)"),
    META_SIG("io", "in_bool", "io.in_bool(prompt?)"),
    META_SIG("io", "in_list", "io.in_list(prompt?)"),
    META_SIG("io", "in_object", "io.in_object(prompt?)"),
    META_SIG("io", "in_bools", "io.in_bools(prompt?)"),
    META_SIG("str", "to_num", "str.to_num(s)"),
    META_SIG("str", "to_bool", "str.to_bool(s)"),
    META_SIG("str", "len", "str.len(s)"),
    META_SIG("str", "repeat", "str.repeat(s, n)"),
    META_SIG("str", "concat", "str.concat(s1, s2, ...)"),
    META_SIG("str", "slice", "str.slice(s, start, end)"),
    META_SIG("str", "index_of", "str.index_of(haystack, needle)"),
    META_SIG("str", "contains", "str.contains(haystack, needle)"),
    META_SIG("str", "starts_with", "str.starts_with(s, prefix)"),
    META_SIG("str", "ends_with", "str.ends_with(s, suffix)"),
    META_SIG("str", "trim", "str.trim(s)"),
    META_SIG("str", "split", "str.split(s, sep)"),
    META_SIG("str", "join", "str.join(sep, list)"),
    META_SIG("str", "lower", "str.lower(s)"),
    META_SIG("str", "upper", "str.upper(s)"),
    META_SIG("str", "replace", "str.replace(s, old, new)"),
    META_SIG("str", "replace_all", "str.replace_all(s, old, new)"),
    META_SIG("json", "parse", "json.parse(s)"),
    META_SIG("json", "parse_list", "json.parse_list(s)"),
    META_SIG("json", "parse_object", "json.parse_object(s)"),
    META_SIG("json", "parse_bools", "json.parse_bools(s)"),
    META_SIG("json", "stringify", "json.stringify(v)"),
    META_SIG("json", "check", "json.check(obj, expression)"),
    META_SIG("json", "find", "json.find(obj, expression, returnPath)"),
    META_SIG("json", "count", "json.count(obj, expression)"),
    META_SIG("math.trig", "sin", "math.trig.sin(x)"),
    META_SIG("math.trig", "cos", "math.trig.cos(x)"),
    META_SIG("math.trig", "tan", "math.trig.tan(x)"),
    META_SIG("math.trig", "num_pi", "math.trig.num_pi()"),
    META_SIG("math.trig", "num_tau", "math.trig.num_tau()"),
    META_SIG("math.trig", "deg_to_rad", "math.trig.deg_to_rad(deg)"),
    META_SIG("math.trig", "rad_to_deg", "math.trig.rad_to_deg(rad)"),
    META_SIG("math.trig", "sin_deg", "math.trig.sin_deg(deg)"),
    META_SIG("math.trig", "cos_deg", "math.trig.cos_deg(deg)"),
    META_SIG("math.trig", "tan_deg", "math.trig.tan_deg(deg)"),
    META_SIG("math.stats", "mean", "math.stats.mean(xs)"),
    META_SIG("math.stats", "median", "math.stats.median(xs)"),
    META_SIG("math.stats", "var", "math.stats.var(xs, n)"),
    META_SIG("math.stats", "stdev", "math.stats.stdev(xs, n)"),
    META_SIG("math", "pow", "math.pow(x, y)"),
    META_SIG("math", "sqrt", "math.sqrt(x)"),
    META_SIG("math", "exp", "math.exp(x)"),
    META_SIG("math", "log", "math.log(x)"),
    META_SIG("math", "log10", "math.log10(x)"),
    META_SIG("math", "floor", "math.floor(x)"),
    META_SIG("math", "ceil", "math.ceil(x)"),
    META_SIG("math", "round", "math.round(x)"),
    META_SIG("math", "mod", "math.mod(x, y)"),
    META_SIG("math", "floor_mod", "math.floor_mod(a, b)"),
    META_SIG("math", "sum", "math.sum(xs)"),
    META_SIG("math", "min", "math.min(xs)"),
    META_SIG("math", "max", "math.max(xs)"),
    META_SIG("math", "sum2", "math.sum2(a, b)"),
    META_SIG("math", "min2", "math.min2(a, b)"),
    META_SIG("math", "max2", "math.max2(a, b)"),
    META_SIG("math", "num_pi", "math.num_pi()"),
    META_SIG("math", "num_tau", "math.num_tau()"),
    META_SIG("math", "num_e", "math.num_e()"),
    META_SIG("math", "calc", "math.calc(expr)"),
    META_SIG("list", "empty", "list.empty()"),
    META_SIG("list", "pack", "list.pack(v1, v2, ...)"),
    META_SIG("list", "push", "list.push(list, val)"),
    META_SIG("list", "get", "list.get(list, index)"),
    META_SIG("list", "len", "list.len(list)"),
    META_SIG("list", "prepend", "list.prepend(list, val)"),
    META_SIG("list", "insert", "list.insert(list, index, val)"),
    META_SIG("list", "set", "list.set(list, index, val)"),
    META_SIG("list", "index_of", "list.index_of(list, val)"),
    META_SIG("list", "contains", "list.contains(list, val)"),
    META_SIG("list", "remove_at", "list.remove_at(list, index)"),
    META_SIG("list", "slice", "list.slice(list, start, end)"),
    META_SIG("list", "splice", "list.splice(list, start, count)"),
    META_SIG("list", "range", "list.range(start, stop, step?)"),
    META_SIG("list", "repeat", "list.repeat(n, value)"),
    META_SIG("obj", "empty", "obj.empty()"),
    META_SIG("obj", "get", "obj.get(obj, pathString)"),
    META_SIG("obj", "set", "obj.set(obj, pathString, val)"),
    META_SIG("obj", "has", "obj.has(obj, pathString)"),
    META_SIG("obj", "len", "obj.len(obj)"),
    META_SIG("obj", "remove", "obj.remove(obj, pathString)"),
    META_SIG("obj", "keys", "obj.keys(obj)"),
    META_SIG("obj", "values", "obj.values(obj)"),
    META_SIG("obj", "set2", "obj.set2(pathExpr, val)"),
    META_SIG("mem", "vars_max", "mem.vars_max()"),
    META_SIG("mem", "vars_used", "mem.vars_used()"),
    META_SIG("mem", "vars_avail", "mem.vars_avail()"),
    META_SIG("mem", "list_max", "mem.list_max()"),
    META_SIG("mem", "list_used", "mem.list_used()"),
    META_SIG("mem", "list_avail", "mem.list_avail()"),
    META_SIG("mem", "object_max", "mem.object_max()"),
    META_SIG("mem", "object_used", "mem.object_used()"),
    META_SIG("mem", "object_avail", "mem.object_avail()"),
    META_SIG("mem", "strref_max", "mem.strref_max()"),
    META_SIG("mem", "strref_used", "mem.strref_used()"),
    META_SIG("mem", "strref_avail", "mem.strref_avail()"),
    META_SIG("mem", "str_used", "mem.str_used()"),
    META_SIG("mem", "bool_used", "mem.bool_used()"),
    META_SIG("mem", "num_used", "mem.num_used()"),
    META_SIG("mem", "null_used", "mem.null_used()"),
    META_SIG("io", "docs", "io.docs(query)"),
    META_SIG("io", "ctxin", "io.ctxin(source)"),
    META_SIG("io", "ctxout", "io.ctxout(destination)"),
    META_SIG("io", "ctxerr", "io.ctxerr(destination)"),
    META_SIG("io", "err", "io.err(expr)"),
    META_SIG("io", "errln", "io.errln(expr)"),
    META_SIG("mem", "ref_empty", "mem.ref_empty()"),
    META_SIG("mem", "ref_from", "mem.ref_from(s)"),
    META_SIG("file", "readCtx", "file.readCtx(path)"),
    META_SIG("file", "createCtx", "file.createCtx(path)"),
    META_SIG("file", "writeCtx", "file.writeCtx(path)"),
    META_SIG("file", "appendCtx", "file.appendCtx(path)"),
    META_SIG("file", "readWriteCtx", "file.readWriteCtx(path)"),
    META_SIG("file", "readln", "file.readln(fp)"),
    META_SIG("file", "read", "file.read(fp, n?)"),
    META_SIG("file", "write", "file.write(fp, data)"),
    META_SIG("file", "writeln", "file.writeln(fp, data)"),
    META_SIG("file", "writeBytes", "file.writeBytes(fp, data)"),
    META_SIG("file", "flush", "file.flush(fp)"),
    META_SIG("file", "pos", "file.pos(fp)"),
    META_SIG("file", "size", "file.size(fp)"),
    META_SIG("file", "setpos", "file.setpos(fp, n)"),
    META_SIG("file", "setposrel", "file.setposrel(fp, delta)"),
    META_SIG("file", "iseof", "file.iseof(fp)"),
    META_SIG("file", "close", "file.close(fp)"),
    META_SIG("file", "truncate", "file.truncate(fp, len)"),
    META_SIG("file", "sep", "file.sep()"),
    META_SIG("str", "to_date", "str.to_date(s)"),
    META_SIG("str", "to_time", "str.to_time(s)"),
    META_SIG("str", "to_datetime", "str.to_datetime(s)"),
    META_SIG("date", "format", "date.format(src, format?)"),
    META_SIG("date", "parse_auto", "date.parse_auto(s)"),
    META_SIG("date", "parse", "date.parse(s, format)"),
    META_SIG("date", "now", "date.now()"),
    META_SIG("date", "today", "date.today()"),
    META_SIG("date", "add", "date.add(base, modifier)"),
    META_SIG("date", "cmp", "date.cmp(a, b)"),
    META_SIG("date", "to_seconds", "date.to_seconds(x)"),
    META_SIG("date", "from_seconds", "date.from_seconds(n)"),
    META_SIG("date", "to_ms", "date.to_ms(x)"),
    META_SIG("date", "from_ms", "date.from_ms(n)"),
    META_SIG("date", "time_to_sec", "date.time_to_sec(t)"),
    META_SIG("date", "sec_to_time", "date.sec_to_time(n)"),
    META_SIG("date", "run_offset", "date.run_offset(offset)"),
    META_SIG("mem", "type_of", "mem.type_of(v)"),
    META_SIG("vcx", "current", "vcx.current()"),
    META_SIG("vcx", "isactive", "vcx.isactive(ctx)"),
    META_SIG("vcx", "set", "vcx.set(ctx)"),
    META_SIG("vcx", "create", "vcx.create(capacity)"),
    META_SIG("vcx", "createAuto", "vcx.createAuto(seed?)"),
    META_SIG("vcx", "var", "vcx.var(srcCtx, name)"),
    META_SIG("vcx", "hasVar", "vcx.hasVar(ctx, name)"),
    META_SIG("vcx", "varsCopy", "vcx.varsCopy(srcCtx, dstCtx)"),
    META_SIG("vcx", "varsCopyLike", "vcx.varsCopyLike(srcCtx, dstCtx, pattern)"),
    META_SIG("vcx", "varsUsed", "vcx.varsUsed(ctx)"),
    META_SIG("vcx", "varsAvail", "vcx.varsAvail(ctx)"),
    META_SIG("vcx", "varsMax", "vcx.varsMax(ctx)"),
    META_SIG("vcx", "destroy", "vcx.destroy(ctx)"),
    META_SIG("vcx", "varsCopyByNames", "vcx.varsCopyByNames(srcCtx, dstCtx, srcNames, dstNames)"),
    META_SIG("vcx", "callInstr", "vcx.callInstr()"),
    META_SIG("vcx", "dSchemaAllow", "vcx.dSchemaAllow(ctx, allow)"),
    META_SIG("vcx", "dSchemaList", "vcx.dSchemaList(ctx, list)"),
    META_SIG("vcx", "bindCallParams", "vcx.bindCallParams(instrCtx, dstCtx)"),
    META_SIG("vcx", "copyCallReturn", "vcx.copyCallReturn(srcCtx, dstCtx, instrCtx)"),
    META_SIG("executor", "uniqueBegin", "executor.uniqueBegin()"),
    META_SIG("executor", "uniqueEnd", "executor.uniqueEnd()"),
    META_SIG("executor", "globalBegin", "executor.globalBegin()"),
    META_SIG("executor", "globalEnd", "executor.globalEnd()"),
    META_SIG("csv", "reader", "csv.reader(fpId)"),
    META_SIG("csv", "writer", "csv.writer(fpId)"),
    META_SIG("csv", "close", "csv.close(ridOrWid)"),
    META_SIG("csv", "reset", "csv.reset(rid)"),
    META_SIG("csv", "isEof", "csv.isEof(rid)"),
    META_SIG("csv", "rows", "csv.rows(rid)"),
    META_SIG("csv", "cols", "csv.cols(rid)"),
    META_SIG("csv", "getRow", "csv.getRow(rid)"),
    META_SIG("csv", "getCol", "csv.getCol(rid)"),
    META_SIG("csv", "setRow", "csv.setRow(rid, row)"),
    META_SIG("csv", "next", "csv.next(rid)"),
    META_SIG("csv", "nextCells", "csv.nextCells(rid, len)"),
    META_SIG("csv", "setSeparator", "csv.setSeparator(sess, sep)"),
    META_SIG("csv", "setLineEndings", "csv.setLineEndings(sess, le)"),
    META_SIG("csv", "setEncoding", "csv.setEncoding(sess, enc)"),
    META_SIG("csv", "setQuote", "csv.setQuote(sess, quote)"),
    META_SIG("csv", "writeRows", "csv.writeRows(wid, rowsList)"),
    META_SIG("csv", "writeCols", "csv.writeCols(wid, colsObj)"),
    META_SIG("csv", "flush", "csv.flush(wid)"),
    META_SIG("csv", "getCells", "csv.getCells(rid, x0, y0, xLen, yLen, mode?)"),
    META_SIG("csv", "view", "csv.view(parentId, x, y, width, height)"),
    META_SIG("csv", "closeView", "csv.closeView(viewId)"),
    META_SIG("csv", "set", "csv.set(viewId, x, y, value)"),
    META_SIG("csv", "get", "csv.get(viewId, x, y)"),
    META_SIG("csv", "row", "csv.row(viewId, y)"),
    META_SIG("mem", "slot_type", "mem.slot_type(expr)"),
    META_SIG("mem", "slot_frozen", "mem.slot_frozen(expr)"),
    META_SIG("mem", "slot_const", "mem.slot_const(expr)"),
    META_SIG("mem", "infoResId", "mem.infoResId(id, kind)"),
    META_SIG("list", "is_rect", "list.is_rect(list)"),
    META_SIG("list", "dims", "list.dims(list)"),
    META_SIG("list", "rank", "list.rank(list)"),
    META_SIG("list", "is_matrix", "list.is_matrix(list)"),
    META_SIG("list", "is_vector", "list.is_vector(list)"),
    META_SIG("list", "values_to", "list.values_to(list ; \"type all|any\")"),
    META_SIG("str", "from_num", "str.from_num(x, decimals, group?)"),
    META_SIG("io", "outcls", "io.outcls()"),
    META_SIG("math.mdim", "add", "math.mdim.add(a, b)"),
    META_SIG("math.mdim", "subtract", "math.mdim.subtract(a, b)"),
    META_SIG("math.mdim", "multiply", "math.mdim.multiply(a, b)"),
    META_SIG("math.mdim", "divide", "math.mdim.divide(a, b)"),
    META_SIG("math.mdim", "sum", "math.mdim.sum(x)"),
    META_SIG("math.mdim", "min", "math.mdim.min(x)"),
    META_SIG("math.mdim", "max", "math.mdim.max(x)"),
    META_SIG("math.mdim", "avg", "math.mdim.avg(x)"),
    META_SIG("math.mdim", "dot", "math.mdim.dot(u, v)"),
    META_SIG("math.mdim", "transpose", "math.mdim.transpose(m)"),
    META_SIG("math.mdim", "matmul", "math.mdim.matmul(A, B)"),
    META_SIG("math.mdim", "reshape", "math.mdim.reshape(x, shape)"),
    META_SIG("math.mdim", "determinant", "math.mdim.determinant(m)"),
    META_SIG("math.mdim", "inverse", "math.mdim.inverse(m)"),
    META_SIG("csv", "writeRow", "csv.writeRow(viewId, y, values)"),
    META_SIG("csv", "setObjHeaders", "csv.setObjHeaders(id, keys)"),
    META_SIG("csv", "nextRecord", "csv.nextRecord(id)"),
    META_SIG("csv", "getCollection", "csv.getCollection(id, offset, limit)"),
    META_SIG("csv", "writeRecords", "csv.writeRecords(wid, records)"),
    META_SIG("csv", "writeCollection", "csv.writeCollection(wid, collection)"),
    META_SIG("clock", "now", "clock.now()"),
    META_SIG("clock", "now_us", "clock.now_us()"),
    META_SIG("clock", "create", "clock.create()"),
    META_SIG("clock", "start", "clock.start(id)"),
    META_SIG("clock", "stop", "clock.stop(id)"),
    META_SIG("clock", "reset", "clock.reset(id)"),
    META_SIG("clock", "elapsed", "clock.elapsed(id)"),
    META_SIG("clock", "running", "clock.running(id)"),
    META_SIG("clock", "lap", "clock.lap(id)"),
    META_SIG("clock", "lapCount", "clock.lapCount(id)"),
    META_SIG("clock", "lapLast", "clock.lapLast(id)"),
    META_SIG("clock", "lapGet", "clock.lapGet(id, index)"),
    META_SIG("clock", "lapClear", "clock.lapClear(id)"),
    META_SIG("clock", "close", "clock.close(id)"),
    META_SIG("http", "create", "http.create(method, url)"),
    META_SIG("http", "header", "http.header(id, name, value)"),
    META_SIG("http", "requestBody", "http.requestBody(id, body?)"),
    META_SIG("http", "responseBody", "http.responseBody(id)"),
    META_SIG("http", "timeout", "http.timeout(id, milliseconds)"),
    META_SIG("http", "send", "http.send(id)"),
    META_SIG("http", "status", "http.status(id)"),
    META_SIG("http", "error", "http.error(id)"),
    META_SIG("http", "errorCode", "http.errorCode(id)"),
    META_SIG("http", "close", "http.close(id)"),
    META_SIG("http", "headers", "http.headers(id, object)"),
    META_SIG("http", "json", "http.json(id, value)"),
    META_SIG("http", "responseHeaders", "http.responseHeaders(id)"),
    META_SIG("http", "maxBody", "http.maxBody(id, bytes)"),
    META_SIG("http", "transportOk", "http.transportOk(id)"),
    META_SIG("http", "statusOk", "http.statusOk(id)"),
    META_SIG("http", "requestInfo", "http.requestInfo(id)"),
    META_SIG("http", "responseInfo", "http.responseInfo(id)"),
    META_SIG("http", "maxRedirects", "http.maxRedirects(id, n?)"),
    META_SIG("http", "responseStatuses", "http.responseStatuses(id)"),
    META_SIG("http", "bearer", "http.bearer(id, token)"),
    META_SIG("http", "basic", "http.basic(id, user, pass)"),
    META_SIG("http", "form", "http.form(id, object)"),
    META_SIG("http", "addPart", "http.addPart(id, name, value)"),
    META_SIG("http", "addFilePart", "http.addFilePart(id, name, dataOrFile, filename?)"),
    META_SIG("http", "removePart", "http.removePart(id, name)"),
    META_SIG("http", "resetParts", "http.resetParts(id)"),
    META_SIG("http", "partsLoad", "http.partsLoad(id)"),
    META_SIG("http", "partsMax", "http.partsMax(id, n?)"),
    META_SIG("http", "partInfo", "http.partInfo(id)"),
    META_SIG("env", "has", "env.has(name)"),
    META_SIG("env", "get", "env.get(name, default?)"),
    META_SIG("env", "argc", "env.argc()"),
    META_SIG("env", "args", "env.args()"),
    META_SIG("path", "join", "path.join(a, b, ...)"),
    META_SIG("path", "base", "path.base(p)"),
    META_SIG("path", "dir", "path.dir(p)"),
    META_SIG("path", "ext", "path.ext(p)"),
    META_SIG("path", "normalize", "path.normalize(p)"),
    META_SIG("path", "isAbs", "path.isAbs(p)"),
    META_SIG("fs", "exists", "fs.exists(path)"),
    META_SIG("fs", "isFile", "fs.isFile(path)"),
    META_SIG("fs", "isDir", "fs.isDir(path)"),
    META_SIG("fs", "mkdir", "fs.mkdir(path)"),
    META_SIG("fs", "listDir", "fs.listDir(path)"),
    META_SIG("fs", "remove", "fs.remove(path)"),
    META_SIG("dom", "parseHtml", "dom.parseHtml(html)"),
    META_SIG("dom", "select", "dom.select(page, cssSelector)"),
    META_SIG("dom", "text", "dom.text(node)"),
    META_SIG("dom", "attr", "dom.attr(node, name)"),
    META_SIG("dom", "formFields", "dom.formFields(form)"),
    META_SIG("dom", "close", "dom.close(page)"),
    META_SIG("dom", "tag", "dom.tag(node)"),
    META_SIG("dom", "hasAttr", "dom.hasAttr(node, name)"),
    META_SIG("dom", "classes", "dom.classes(node)"),
    META_SIG("dom", "hasClass", "dom.hasClass(node, className)"),
    META_SIG("dom", "parent", "dom.parent(node)"),
    META_SIG("dom", "children", "dom.children(node)"),
    META_SIG("dom", "next", "dom.next(node)"),
    META_SIG("dom", "prev", "dom.prev(node)"),
    META_SIG("dom", "closest", "dom.closest(node, cssSelector)"),
    META_SIG("dom", "value", "dom.value(control)"),
    META_SIG("dom", "data", "dom.data(node, name)"),
    META_SIG("dom", "inputType", "dom.inputType(input)"),
    META_SIG("dom", "checked", "dom.checked(input)"),
    META_SIG("dom", "disabled", "dom.disabled(control)"),
    META_SIG("dom", "required", "dom.required(control)"),
    META_SIG("dom", "options", "dom.options(select)"),
    META_SIG("dom", "selectedOptions", "dom.selectedOptions(select)"),
    META_SIG("dom", "id", "dom.id(node)"),
    META_SIG("dom", "textContent", "dom.textContent(node)"),
    META_SIG("dom", "innerText", "dom.innerText(node)"),
    META_SIG("dom", "html", "dom.html(node)"),
    META_SIG("dom", "outerHtml", "dom.outerHtml(node)"),
    META_SIG("dom", "prop", "dom.prop(node, name)"),
    META_SIG("dom", "createElement", "dom.createElement(page, tag)"),
    META_SIG("dom", "createText", "dom.createText(page, text)"),
    META_SIG("dom", "append", "dom.append(parent, child)"),
    META_SIG("dom", "prepend", "dom.prepend(parent, child)"),
    META_SIG("dom", "insertBefore", "dom.insertBefore(parent, child, reference)"),
    META_SIG("dom", "remove", "dom.remove(node)"),
    META_SIG("dom", "clear", "dom.clear(node)"),
    META_SIG("dom", "setAttr", "dom.setAttr(node, name, value)"),
    META_SIG("dom", "removeAttr", "dom.removeAttr(node, name)"),
    META_SIG("dom", "setData", "dom.setData(node, name, value)"),
    META_SIG("dom", "setProp", "dom.setProp(node, name, value)"),
    META_SIG("dom", "setText", "dom.setText(node, text)"),
    META_SIG("dom", "createComment", "dom.createComment(page, text)"),
    META_SIG("dom", "replace", "dom.replace(parent, oldNode, newNode)"),
    META_SIG("dom", "setHtml", "dom.setHtml(node, html)"),
    META_SIG("dom", "createFrag", "dom.createFrag(page)"),
    META_SIG("dom", "clone", "dom.clone(node, deep)"),
    META_SIG("math", "seed", "math.seed(n)"),
    META_SIG("math", "random", "math.random(min?, max?)"),
    META_SIG("enc", "encode", "enc.encode(scheme, data)"),
    META_SIG("enc", "decode", "enc.decode(scheme, data)"),
    META_SIG("re", "test", "re.test(pattern, subject)"),
    META_SIG("re", "match", "re.match(pattern, subject)"),
    META_SIG("re", "find", "re.find(pattern, subject)"),
    META_SIG("re", "replace", "re.replace(pattern, subject, replacement)"),
    META_SIG("re", "split", "re.split(pattern, subject)"),
    META_SIG("hash", "digest", "hash.digest(algo, data)"),
    META_SIG("hash", "hmac", "hash.hmac(algo, key, data)"),
    META_SIG("hash", "randomBytes", "hash.randomBytes(n)"),
    META_SIG("bytes", "read", "bytes.read(data, offset ; format)"),
    META_SIG("bytes", "write", "bytes.write(value ; format)"),
    META_SIG("bytes", "concat", "bytes.concat(a, b)"),
    META_SIG("bytes", "slice", "bytes.slice(data, offset, length)"),
    META_SIG("bytes", "len", "bytes.len(data)"),
    META_SIG("bytes", "writeStr", "bytes.writeStr(data)"),
    META_SIG("task", "spawn", "task.spawn(#block, ...)"),
    META_SIG("task", "spawnUi", "task.spawnUi(#block, ...)"),
    META_SIG("task", "wait", "task.wait(taskId)"),
    META_SIG("task", "state", "task.state(taskId)"),
    META_SIG("task", "result", "task.result(taskId)"),
    META_SIG("task", "spawnFor", "task.spawnFor(sourceId, sourceKind, eventName, #handler, options?, ...)"),
    META_SIG("task", "spawnForMode", "task.spawnForMode(sourceId, sourceKind, eventName, #handler, mode, ...)"),
    META_SIG("task", "spawnForLimit", "task.spawnForLimit(sourceId, sourceKind, eventName, #handler, mode, maxActive, ...)"),
    META_SIG("task", "stopFor", "task.stopFor(subscriptionId)"),
    META_SIG("task", "cancelFor", "task.cancelFor(subscriptionId)"),
    META_SIG("task", "cancel", "task.cancel(taskId)"),
    META_SIG("task", "shutdown", "task.shutdown()"),
    META_SIG("channel", "create", "channel.create()"),
    META_SIG("channel", "set", "channel.set(channelId, name, value)"),
    META_SIG("channel", "var", "channel.var(channelId, name)"),
    META_SIG("channel", "lock", "channel.lock(channelId)"),
    META_SIG("channel", "unlock", "channel.unlock(channelId)"),
    META_SIG("channel", "revert", "channel.revert(channelId)"),
    META_SIG("channel", "destroy", "channel.destroy(channelId)"),
    META_SIG("sockets", "wsSupported", "sockets.wsSupported()"),
    META_SIG("sockets", "wsConnect", "sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)"),
    META_SIG("sockets", "wsSend", "sockets.wsSend(socketId, message)"),
    META_SIG("sockets", "wsSendBinary", "sockets.wsSendBinary(socketId, bytes)"),
    META_SIG("sockets", "wsClose", "sockets.wsClose(socketId)"),
    META_SIG("sockets", "wsListen", "sockets.wsListen(host, port, backlog?)"),
    META_SIG("sockets", "wsStop", "sockets.wsStop(listenerId)"),
    META_SIG("sockets", "wsSource", "sockets.wsSource(listenerId)"),
    META_SIG("sockets", "wsServerSend", "sockets.wsServerSend(peerId, message)"),
    META_SIG("sockets", "wsServerSendBinary", "sockets.wsServerSendBinary(peerId, bytes)"),
    META_SIG("sockets", "wsServerClose", "sockets.wsServerClose(peerId)"),
    META_SIG("sockets", "wsPeerState", "sockets.wsPeerState(peerId)"),
    META_SIG("sockets", "wsListenerState", "sockets.wsListenerState(listenerId)"),
    META_SIG("sockets", "wsListenerPeers", "sockets.wsListenerPeers(listenerId)"),
    META_SIG("sockets", "wsServerCloseAll", "sockets.wsServerCloseAll(listenerId)"),
    META_SIG("sockets", "tcpConnect", "sockets.tcpConnect(host, port, timeoutMs?)"),
    META_SIG("sockets", "tcpPeerSource", "sockets.tcpPeerSource(socketId)"),
    META_SIG("sockets", "tcpListen", "sockets.tcpListen(host, port, backlog?)"),
    META_SIG("sockets", "tcpSource", "sockets.tcpSource(listenerId)"),
    META_SIG("sockets", "tcpBoundPort", "sockets.tcpBoundPort(listenerId)"),
    META_SIG("sockets", "tcpStop", "sockets.tcpStop(listenerId)"),
    META_SIG("sockets", "tcpSend", "sockets.tcpSend(peerId, bytes)"),
    META_SIG("sockets", "tcpShutdownWrite", "sockets.tcpShutdownWrite(peerId)"),
    META_SIG("sockets", "tcpClose", "sockets.tcpClose(peerId)"),
    META_SIG("sockets", "tcpPeerState", "sockets.tcpPeerState(peerId)"),
    META_SIG("sockets", "tcpListenerState", "sockets.tcpListenerState(listenerId)"),
    META_SIG("sockets", "udpBind", "sockets.udpBind(host, port)"),
    META_SIG("sockets", "udpSource", "sockets.udpSource(socketId)"),
    META_SIG("sockets", "udpBoundPort", "sockets.udpBoundPort(socketId)"),
    META_SIG("sockets", "udpSendTo", "sockets.udpSendTo(socketId, host, port, bytes)"),
    META_SIG("sockets", "udpClose", "sockets.udpClose(socketId)"),
    META_SIG("sockets", "udpState", "sockets.udpState(socketId)"),
    META_SIG("task", "sleep", "task.sleep(milliseconds)"),
    META_SIG("sync", "mxCreate", "sync.mxCreate()"),
    META_SIG("sync", "mxLock", "sync.mxLock(mutexId)"),
    META_SIG("sync", "mxUnlock", "sync.mxUnlock(mutexId)"),
    META_SIG("sync", "mxClose", "sync.mxClose(mutexId)"),
    META_SIG("sync", "mxState", "sync.mxState(mutexId)"),
    META_SIG("sync", "mxRecover", "sync.mxRecover(mutexId)"),
    META_SIG("sync", "nlLock", "sync.nlLock(name)"),
    META_SIG("sync", "nlTryLock", "sync.nlTryLock(name)"),
    META_SIG("sync", "nlUnlock", "sync.nlUnlock(name)"),
    META_SIG("sync", "rlCreate", "sync.rlCreate()"),
    META_SIG("sync", "rlLock", "sync.rlLock(resourceLockId, namespace, keys)"),
    META_SIG("sync", "rlTryLock", "sync.rlTryLock(resourceLockId, namespace, keys)"),
    META_SIG("sync", "rlUnlock", "sync.rlUnlock(resourceLockId, namespace, keys)"),
    META_SIG("sync", "rlClose", "sync.rlClose(resourceLockId)"),
    META_SIG("sync", "rlIsLocked", "sync.rlIsLocked(resourceLockId, namespace, key)"),
    META_SIG("sync", "rlHasLock", "sync.rlHasLock(resourceLockId, namespace, key)"),
    META_SIG("sync", "rwCreate", "sync.rwCreate()"),
    META_SIG("sync", "rwReadLock", "sync.rwReadLock(rwLockId)"),
    META_SIG("sync", "rwTryReadLock", "sync.rwTryReadLock(rwLockId)"),
    META_SIG("sync", "rwReadUnlock", "sync.rwReadUnlock(rwLockId)"),
    META_SIG("sync", "rwWriteLock", "sync.rwWriteLock(rwLockId)"),
    META_SIG("sync", "rwTryWriteLock", "sync.rwTryWriteLock(rwLockId)"),
    META_SIG("sync", "rwWriteUnlock", "sync.rwWriteUnlock(rwLockId)"),
    META_SIG("sync", "rwState", "sync.rwState(rwLockId)"),
    META_SIG("sync", "rwRecover", "sync.rwRecover(rwLockId)"),
    META_SIG("sync", "rwClose", "sync.rwClose(rwLockId)"),
    META_SIG("sync", "wgCreate", "sync.wgCreate()"),
    META_SIG("sync", "wgAdd", "sync.wgAdd(waitGroupId, taskIds)"),
    META_SIG("sync", "wgClose", "sync.wgClose(waitGroupId)"),
    META_SIG("sync", "wgWait", "sync.wgWait(waitGroupId)"),
    META_SIG("sync", "brCreate", "sync.brCreate(taskIds)"),
    META_SIG("sync", "brWait", "sync.brWait(barrierId)"),
    META_SIG("sync", "ocCreate", "sync.ocCreate()"),
    META_SIG("sync", "ocRun", "sync.ocRun(onceId, #initializer)"),
    META_SIG("sync", "ocClose", "sync.ocClose(onceId)"),
    META_SIG("sync", "atCreate", "sync.atCreate(initialValue)"),
    META_SIG("sync", "atLoad", "sync.atLoad(atomicId)"),
    META_SIG("sync", "atStore", "sync.atStore(atomicId, value)"),
    META_SIG("sync", "atAdd", "sync.atAdd(atomicId, delta)"),
    META_SIG("sync", "atSwap", "sync.atSwap(atomicId, value)"),
    META_SIG("sync", "atSwapIf", "sync.atSwapIf(atomicId, expected, desired)"),
    META_SIG("sync", "atClose", "sync.atClose(atomicId)"),
    META_SIG("sync", "brGen", "sync.brGen(barrierId)"),
    META_SIG("sync", "brState", "sync.brState(barrierId)"),
    META_SIG("sync", "brClose", "sync.brClose(barrierId)"),
    META_SIG("mq", "create", "mq.create(capacity)"),
    META_SIG("mq", "trySend", "mq.trySend(queue, payload)"),
    META_SIG("mq", "count", "mq.count(queue)"),
    META_SIG("mq", "drop", "mq.drop(queue)"),
    META_SIG("mq", "sendLock", "mq.sendLock(queue)"),
    META_SIG("mq", "sendUnlock", "mq.sendUnlock(queue)"),
    META_SIG("mq", "close", "mq.close(queue)"),
    META_SIG("mq", "tryReceive", "mq.tryReceive(queue) -> {messageId, payload} | null"),
    META_SIG("mq", "ack", "mq.ack(queue, messageId)"),
    META_SIG("mq", "nack", "mq.nack(queue, messageId, requeue)"),
    META_SIG("mq", "getNRs", "mq.getNRs(queue, count) -> list<{messageId, reason, attempts, consumerTaskId}>"),
    META_SIG("mq", "getById", "mq.getById(queue, messageId) -> payload"),
    META_SIG("mq", "requeue", "mq.requeue(queue, messageId)"),
    META_SIG("mq", "discard", "mq.discard(queue, messageId)"),
    META_SIG("mq", "setRetryPolicy", "mq.setRetryPolicy(queue, {maxAttempts, retryDelay, backoff, maxRetryDelay})"),
    META_SIG("mq", "setDeadLetterQueue", "mq.setDeadLetterQueue(sourceQueue, deadQueue)"),
    META_SIG("mq", "deadLetter", "mq.deadLetter(sourceQueue, messageId)"),
    META_SIG("mq", "getDLQs", "mq.getDLQs(dlqQueue, count) -> list<{messageId, reason, attempts, consumerTaskId}>"),
    META_SIG("mq", "getDLQById", "mq.getDLQById(dlqQueue, messageId) -> payload"),
    META_SIG("mq", "requeueFromDLQ", "mq.requeueFromDLQ(dlqQueue, messageId, destinationQueue)"),
    META_SIG("mq", "discardDLQ", "mq.discardDLQ(dlqQueue, messageId)"),
    META_SIG("mq", "stats", "mq.stats(queue) -> {capacity, ready, inFlight, delayed, noReply, total, available}"),
    META_SIG("mq", "consumerStats", "mq.consumerStats(queue, consumerTaskId) -> {delivered, acked, nacked, failed, panicked, cancelled, noReply, retried}"),
    META_SIG("mq", "retryStats", "mq.retryStats(queue) -> {scheduled, pending, promoted, exhausted, failed, panicked}"),
    META_SIG("mq", "dlqStats", "mq.dlqStats(dlqQueue) -> {received, pending, requeued, discarded}"),
    META_SIG("mq", "send", "mq.send(queue, payload) — blocking"),
    META_SIG("mq", "receive", "mq.receive(queue) -> {messageId, payload} — blocking"),
    META_SIG("mq", "receiveUntil", "mq.receiveUntil(queue, timeoutMs) -> {messageId, payload} | null — blocking with timeout"),
    META_SIG("uiweb", "create", "uiweb.create() -> windowId"),
    META_SIG("uiweb", "start", "uiweb.start() -> ui"),
    META_SIG("uiweb", "html", "uiweb.html(windowId, html)"),
    META_SIG("uiweb", "evaljs", "uiweb.evaljs(windowId, javascript)"),
    META_SIG("uiweb", "close", "uiweb.close(windowId)"),
    META_SIG("uiweb", "stop", "uiweb.stop(ui)"),
    META_SIG("uiweb", "wait", "uiweb.wait(ui) — blocking"),
    META_SIG("uiweb", "state", "uiweb.state(ui) -> created | running | stopped"),
    META_SIG("uiweb", "title", "uiweb.title(windowId, title)"),
    META_SIG("tls", "connect", "tls.connect(host, port, timeoutMs?, peerHostname?, caFile?)"),
    META_SIG("tls", "listen", "tls.listen(host, port, certificateFile, privateKeyFile, backlog?)"),
    META_SIG("wss", "connect", "wss.connect(url, connectTimeoutMs?, maxFrameBytes?)"),
    META_SIG("wss", "listen", "wss.listen(host, port, certificateFile, privateKeyFile, backlog?)"),
    META_SIG("jwt", "sign", "jwt.sign(claims, key, options)"),
    META_SIG("jwt", "verify", "jwt.verify(token, key, options)"),
    META_SIG("jwt", "decode", "jwt.decode(token)"),
    META_SIG("jwt", "header", "jwt.header(token)"),
    META_SIG("jwt", "claims", "jwt.claims(token)"),
    META_SIG("task", "createTopic", "task.createTopic()"),
    META_SIG("task", "createEvent", "task.createEvent(topicId, eventName)"),
    META_SIG("task", "emit", "task.emit(topicId, eventName, value)"),
    META_SIG("task", "closeEvent", "task.closeEvent(topicId, eventName)"),
    META_SIG("task", "closeTopic", "task.closeTopic(topicId)"),
    META_SIG("task", "waitForStarted", "task.waitForStarted(sub, 'task.sub', count, timeoutMs?)"),
    META_SIG("task", "waitForCompleted", "task.waitForCompleted(sub, 'task.sub', count, timeoutMs?)"),
    META_SIG("task", "waitForAll", "task.waitForAll(sub, 'task.sub', timeoutMs?)"),
    META_SIG("task", "waitForIdle", "task.waitForIdle(sub, 'task.sub', idleMs, timeoutMs?)"),
    META_SIG("dbsl", "open", "dbsl.open(path)"),
    META_SIG("dbsl", "close", "dbsl.close(db)"),
    META_SIG("dbsl", "exec", "dbsl.exec(db, sql)"),
    META_SIG("dbsl", "prepare", "dbsl.prepare(db, sql)"),
    META_SIG("dbsl", "bind", "dbsl.bind(stmt, index, value)"),
    META_SIG("dbsl", "step", "dbsl.step(stmt)"),
    META_SIG("dbsl", "column", "dbsl.column(stmt, index)"),
    META_SIG("dbsl", "finalize", "dbsl.finalize(stmt)"),
    META_SIG("dbsl", "columnCount", "dbsl.columnCount(stmt)"),
    META_SIG("dbsl", "columnName", "dbsl.columnName(stmt, index)"),
    META_SIG("dbsl", "columnNames", "dbsl.columnNames(stmt)"),
    META_SIG("dbsl", "row", "dbsl.row(stmt)"),
    META_SIG("dbsl", "rowObj", "dbsl.rowObj(stmt)"),
    META_SIG("dbsl", "affectedRows", "dbsl.affectedRows(db)"),
    META_SIG("dbsl", "lastInsertId", "dbsl.lastInsertId(db)"),
    META_SIG("dblm", "open", "dblm.open(path, options?)"),
    META_SIG("dblm", "close", "dblm.close(db)"),
    META_SIG("dblm", "get", "dblm.get(db, key)"),
    META_SIG("dblm", "getPath", "dblm.getPath(dbOrTransaction, key, path) -> JSON text or null"),
    META_SIG("dblm", "setPath", "dblm.setPath(dbOrTransaction, key, path, jsonValue) -> BOOL"),
    META_SIG("dblm", "delPath", "dblm.delPath(dbOrTransaction, key, path) -> BOOL"),
    META_SIG("dblm", "set", "dblm.set(db, key, value)"),
    META_SIG("dblm", "del", "dblm.del(db, key)"),
    META_SIG("dblm", "has", "dblm.has(db, key)"),
    META_SIG("dblm", "sync", "dblm.sync(db)"),
    META_SIG("dblm", "count", "dblm.count(dbOrTransaction[, keysSelector, query])"),
    META_SIG("dblm", "begin", "dblm.begin(db, mode?) -> transaction"),
    META_SIG("dblm", "commit", "dblm.commit(transaction)"),
    META_SIG("dblm", "abort", "dblm.abort(transaction)"),
    META_SIG("dblm", "cursor", "dblm.cursor(dbOrTransaction) -> cursor"),
    META_SIG("dblm", "cursorClose", "dblm.cursorClose(cursor)"),
    META_SIG("dblm", "first", "dblm.first(cursor) -> BOOL"),
    META_SIG("dblm", "last", "dblm.last(cursor) -> BOOL"),
    META_SIG("dblm", "next", "dblm.next(cursor) -> BOOL"),
    META_SIG("dblm", "prev", "dblm.prev(cursor) -> BOOL"),
    META_SIG("dblm", "seek", "dblm.seek(cursor, key) -> BOOL (first key >= key)"),
    META_SIG("dblm", "cursorKey", "dblm.cursorKey(cursor) -> STRING"),
    META_SIG("dblm", "cursorValue", "dblm.cursorValue(cursor) -> STRING"),
    META_SIG("dblm", "find", "dblm.find(dbOrTransaction, keysSelector, query, limit, offset) -> LIST<{key,value}>"),
    META_SIG("dblm", "indexDefine", "dblm.indexDefine(db, name, jsonPath, unique?) -> BOOL"),
    META_SIG("dblm", "indexDrop", "dblm.indexDrop(db, name) -> BOOL"),
    META_SIG("dblm", "indexList", "dblm.indexList(dbOrTransaction) -> LIST<{name,path,unique,ready}>"),
    META_SIG("dblm", "indexBuild", "dblm.indexBuild(db, name) -> BOOL"),
    META_SIG("dblm", "indexRebuild", "dblm.indexRebuild(db, name) -> BOOL"),
    META_SIG("dblm", "indexRebuildStart", "dblm.indexRebuildStart(db, name) -> BOOL (create or resume)"),
    META_SIG("dblm", "indexRebuildStep", "dblm.indexRebuildStep(db, name, batchSize) -> status"),
    META_SIG("dblm", "indexRebuildStatus", "dblm.indexRebuildStatus(dbOrTransaction, name) -> status"),
    META_SIG("dblm", "indexRebuildStop", "dblm.indexRebuildStop(db, name) -> BOOL"),
    META_SIG("dblm", "indexRebuildDrop", "dblm.indexRebuildDrop(db, name) -> BOOL"),
    META_SIG("dblm", "indexLookup", "dblm.indexLookup(dbOrTransaction, name, value, limit?, offset?) -> LIST<STRING>"),
    META_SIG("dblm", "indexLookupPrefix", "dblm.indexLookupPrefix(dbOrTransaction, name, prefix, limit?, offset?) -> LIST<STRING>"),
    META_SIG("dblm", "indexLookupRange", "dblm.indexLookupRange(dbOrTransaction, name, start, end, limit?, offset?) -> LIST<STRING> (inclusive STRING range, bytewise order)"),
    META_SIG("dblm", "indexCheck", "dblm.indexCheck(dbOrTransaction, name) -> {valid,checkedRecords,expectedEntries,actualEntries,missingEntries,orphanEntries}"),
    META_SIG("dblm", "explain", "dblm.explain(dbOrTransaction, keysSelector, query) -> {plan,reason,indexes}"),
    META_SIG("dblm", "explainAnalyze", "dblm.explainAnalyze(dbOrTransaction, keysSelector, query, keyQuery?) -> JSON analysis object; optional keyQuery compares READY Key Tags and JSON index candidate estimates"),
    META_SIG("dblm", "delWhere", "dblm.delWhere(db, keysSelector, query) -> NUMBER deleted"),
    META_SIG("dblm", "delPrefixKeys", "dblm.delPrefixKeys(db, prefix) -> NUMBER deleted"),
    META_SIG("dblm", "clear", "dblm.clear(db) -> NUMBER deleted; keeps index definitions"),
    META_SIG("dblm", "reset", "dblm.reset(db) -> BOOL; removes all records and index definitions"),
    META_SIG("dblm", "keyTagRebuildStart", "dblm.keyTagRebuildStart(db) -> BOOL (create or resume Key Tags backfill)"),
    META_SIG("dblm", "keyTagRebuildStep", "dblm.keyTagRebuildStep(db, batchSize) -> status"),
    META_SIG("dblm", "keyTagRebuildStatus", "dblm.keyTagRebuildStatus(db) -> status"),
    META_SIG("dblm", "numericIndexBuild", "dblm.numericIndexBuild(db) -> BOOL (create or resume numeric Key Tags backfill)"),
    META_SIG("dblm", "numericIndexBuildStep", "dblm.numericIndexBuildStep(db, batchSize) -> status"),
    META_SIG("dblm", "numericIndexBuildStatus", "dblm.numericIndexBuildStatus(db) -> status"),
    META_SIG("dblm", "storageStats", "dblm.storageStats(db) -> {mapSize,dataFileBytes,usedBytes,freeMapBytes,usedPercent,freePercent,pageSize,lastPage,lastTxnId,maxReaders,numReaders,mainBranchPages,mainLeafPages,mainOverflowPages,mainEntries}"),
    META_SIG("dblm", "mapGrow", "dblm.mapGrow(db, newMapSize, mode?, timeoutMs?) -> BOOL; grow the process-local LMDB map"),
    META_SIG("dblm", "resizeState", "dblm.resizeState(db) -> {resizeId,mode,status,oldMapSize,newMapSize,errMsg}"),
    META_SIG("dblm", "waitResize", "dblm.waitResize(db, timeoutMs?) -> {resizeId,mode,status,oldMapSize,newMapSize,errMsg}; parks the calling task until the active resize finishes or timeout"),
    META_SIG("dblm", "keyTagStats", "dblm.keyTagStats(dbOrTransaction) -> {keyTagMode,tagRecords,hashEntries,postingEntries,tagsWithoutPostings,orphanPostings}"),
    META_SIG("dblm", "keyTagPrune", "dblm.keyTagPrune(dbOrWriteTransaction) -> {dictionaryRecordsRemoved,hashEntriesRemoved,orphanPostingsRemoved}; atomically removes unused Key Tags dictionary records and stale hash/posting entries"),
    META_SIG("dblm", "setVal", "dblm.setVal(dbOrTransaction, key, value) -> BOOL; jsonFormat 1 only"),
    META_SIG("dblm", "getVal", "dblm.getVal(dbOrTransaction, key) -> JSON value; jsonFormat 1 only"),
    META_SIG("dblm", "setPathVal", "dblm.setPathVal(dbOrTransaction, key, path, value) -> BOOL; jsonFormat 1 only"),
    META_SIG("dblm", "getPathVal", "dblm.getPathVal(dbOrTransaction, key, path) -> JSON value; jsonFormat 1 only"),

    META_SIG("panic", "isExt", "panic.isExt()"),
    META_SIG("panic", "extError", "panic.extError()"),
    META_SIG("panic", "extErrCode", "panic.extErrCode()"),
    META_SIG("panic", "extErrCode2", "panic.extErrCode2()"),
    META_SIG("panic", "extErrSource", "panic.extErrSource()"),
    META_SIG("guard", "truly", "guard.truly(expression)"),
    META_SIG("guard", "falsely", "guard.falsely(expression)"),
    META_SIG("dbmar", "open", "dbmar.open(dsn)"),
    META_SIG("dbmar", "close", "dbmar.close(db)"),
    META_SIG("dbmar", "exec", "dbmar.exec(db, sql)"),
    META_SIG("dbmar", "prepare", "dbmar.prepare(db, sql)"),
    META_SIG("dbmar", "bind", "dbmar.bind(stmt, index, value)"),
    META_SIG("dbmar", "step", "dbmar.step(stmt)"),
    META_SIG("dbmar", "column", "dbmar.column(stmt, index)"),
    META_SIG("dbmar", "finalize", "dbmar.finalize(stmt)"),
    META_SIG("dbmar", "columnCount", "dbmar.columnCount(stmt)"),
    META_SIG("dbmar", "columnName", "dbmar.columnName(stmt, index)"),
    META_SIG("dbmar", "columnNames", "dbmar.columnNames(stmt)"),
    META_SIG("dbmar", "row", "dbmar.row(stmt)"),
    META_SIG("dbmar", "rowObj", "dbmar.rowObj(stmt)"),
    META_SIG("dbmar", "affectedRows", "dbmar.affectedRows(db)"),
    META_SIG("dbmar", "lastInsertId", "dbmar.lastInsertId(db)"),
    META_SIG("dbsl", "binds", "dbsl.binds(stmt, values)"),
    META_SIG("dbmar", "binds", "dbmar.binds(stmt, values)"),
    META_SIG("ffi", "open", "ffi.open(path)"),
    META_SIG("ffi", "symbol", "ffi.symbol(lib, name)"),
    META_SIG("ffi", "signature", "ffi.signature(text)"),
    META_SIG("ffi", "start", "ffi.start(sym, sig, args)"),
    META_SIG("ffi", "wait", "ffi.wait(call)"),
    META_SIG("ffi", "close", "ffi.close(call)"),
    META_SIG("ffi", "closeSymbol", "ffi.closeSymbol(sym)"),
    META_SIG("ffi", "closeLibrary", "ffi.closeLibrary(lib)"),
    META_SIG("ffi", "closeSignature", "ffi.closeSignature(sig)"),
    META_SIG("ffi", "exports", "ffi.exports(lib)"),
    META_SIG("ffi", "symbolInfo", "ffi.symbolInfo(lib, name)"),
    META_SIG("ffi", "find", "ffi.find(lib, pattern)"),
    META_SIG("ffi", "hasSymbol", "ffi.hasSymbol(lib, name)"),
    META_SIG("ffi", "callbackWithTask", "ffi.callbackWithTask(signature)"),
    META_SIG("ffi", "callbackCode", "ffi.callbackCode(callback)"),
    META_SIG("ffi", "closeCallback", "ffi.closeCallback(callback)"),
    META_SIG("ffi", "retireCallback", "ffi.retireCallback(callback)"),
    META_SIG("proc", "create", "proc.create()"),
    META_SIG("proc", "clone", "proc.clone(processId)"),
    META_SIG("proc", "setExecutable", "proc.setExecutable(processId, executable)"),
    META_SIG("proc", "setArgs", "proc.setArgs(processId, args)"),
    META_SIG("proc", "setCwd", "proc.setCwd(processId, path)"),
    META_SIG("proc", "setEnv", "proc.setEnv(processId, name, value)"),
    META_SIG("proc", "unsetEnv", "proc.unsetEnv(processId, name)"),
    META_SIG("proc", "setStdin", "proc.setStdin(processId, mode)"),
    META_SIG("proc", "setStdout", "proc.setStdout(processId, mode)"),
    META_SIG("proc", "setStderr", "proc.setStderr(processId, mode)"),
    META_SIG("proc", "run", "proc.run(processId)"),
    META_SIG("proc", "pid", "proc.pid(processId)"),
    META_SIG("proc", "wait", "proc.wait(processId)"),
    META_SIG("proc", "tryWait", "proc.tryWait(processId)"),
    META_SIG("proc", "exitCode", "proc.exitCode(processId)"),
    META_SIG("proc", "isRunning", "proc.isRunning(processId)"),
    META_SIG("proc", "hasRun", "proc.hasRun(processId)"),
    META_SIG("proc", "pipeTo", "proc.pipeTo(processId1, processId2, ...)") ,
    META_SIG("proc", "addPipeTo", "proc.addPipeTo(pipeGroupId, processId, ...)") ,
    META_SIG("proc", "runPipe", "proc.runPipe(pipeGroupId)"),
    META_SIG("proc", "waitPipe", "proc.waitPipe(pipeGroupId)"),
    META_SIG("proc", "pipeExitCode", "proc.pipeExitCode(pipeGroupId)"),
    META_SIG("proc", "closePipe", "proc.closePipe(pipeGroupId, timeoutMs?)"),
    META_SIG("proc", "read", "proc.read(processId, stream, maxBytes)"),
    META_SIG("proc", "write", "proc.write(processId, data)"),
    META_SIG("proc", "closeStream", "proc.closeStream(processId, stream)"),
    META_SIG("proc", "terminate", "proc.terminate(processId)"),
    META_SIG("proc", "kill", "proc.kill(processId)"),
    META_SIG("proc", "signal", "proc.signal(processId, signal)"),
    META_SIG("proc", "close", "proc.close(processId, timeoutMs?)"),
    META_SIG("proc", "forceClose", "proc.forceClose(processId)"),
    META_SIG("proc", "forceClosePipe", "proc.forceClosePipe(pipeGroupId)"),
    META_SIG("uibash", "createTerm", "uibash.createTerm([options]) -> termId; options.redrawInterval: milliseconds (0 = 1000 ms)"),
    META_SIG("uibash", "termExists", "uibash.termExists(termId) -> BOOL"),
    META_SIG("uibash", "destroyTerm", "uibash.destroyTerm(termId) -> BOOL"),
    META_SIG("uibash", "enter", "uibash.enter(termId) -> BOOL"),
    META_SIG("uibash", "exit", "uibash.exit(termId) -> BOOL"),
    META_SIG("uibash", "wait", "uibash.wait(termId) -> BOOL (cooperatively waits until stop)"),
    META_SIG("uibash", "stop", "uibash.stop(termId) -> BOOL (requests wait to return)"),
    META_SIG("uibash", "pollInput", "uibash.pollInput(termId) -> eventFlags (nonblocking)"),
    META_SIG("uibash", "nextKey", "uibash.nextKey(termId) -> key string | null (enter, tab, backsp, esc, arrowup/down/left/right, f1-f12, ctrl, alt, or character)"),
    META_SIG("uibash", "inputFinish", "uibash.inputFinish(termId) -> BOOL (true when more keys remain)"),
    META_SIG("uibash", "on", "uibash.on(termId, event, #handler, ...) -> subscriptionId (SERIAL)"),
    META_SIG("uibash", "off", "uibash.off(subscriptionId) -> BOOL"),
    META_SIG("uibash", "getSize", "uibash.getSize(termId) -> [rows, columns] | null"),
    META_SIG("uibash", "isEof", "uibash.isEof(termId) -> BOOL"),
    META_SIG("uibash", "write", "uibash.write(termId, text) -> BOOL (append text)"),
    META_SIG("uibash", "writeAt", "uibash.writeAt(termId, x, y, text) -> BOOL (1-based column,row)"),
    META_SIG("uibash", "moveCursor", "uibash.moveCursor(termId, x, y) -> BOOL (1-based column,row)"),
    META_SIG("uibash", "clearLine", "uibash.clearLine(termId, y) -> BOOL (1-based row)"),
    META_SIG("uibash", "clearScreen", "uibash.clearScreen(termId) -> BOOL"),
    META_SIG("uibash", "cursor", "uibash.cursor(termId, visible) -> BOOL"),
    META_SIG("uibash", "flush", "uibash.flush(termId) -> bytesWritten (nonblocking)"),
    META_SIG("uibash", "moveCursorBy", "uibash.moveCursorBy(termId, dx, dy) -> BOOL (relative columns and rows; negative values move left/up)"),
    META_SIG("uibash", "setFg", "uibash.setFg(termId, color) -> BOOL; color: ANSI name, 0..255 palette index, or [r,g,b]"),
    META_SIG("uibash", "setBg", "uibash.setBg(termId, color) -> BOOL; color: ANSI name, 0..255 palette index, or [r,g,b]"),
    META_SIG("uibash", "resetFg", "uibash.resetFg(termId) -> BOOL"),
    META_SIG("uibash", "resetBg", "uibash.resetBg(termId) -> BOOL"),
    META_SIG("uibash", "resetColors", "uibash.resetColors(termId) -> BOOL"),
    META_SIG("uibash", "setStyle", "uibash.setStyle(termId, style|string-list) -> BOOL; bold, dim, italic, underline, blink, reverse, hidden, strikethrough"),
    META_SIG("uibash", "unsetStyle", "uibash.unsetStyle(termId, style|string-list) -> BOOL"),
    META_SIG("uibash", "resetStyle", "uibash.resetStyle(termId) -> BOOL"),
    META_SIG("uibash", "setColors", "uibash.setColors(termId, foreground, background) -> BOOL"),
    META_SIG("math", "conv_unit", "math.conv_unit(v, from, to)"),
    META_SIG("list", "sort", "list.sort(list ; asc|desc?)"),
    META_SIG("list", "sort_multi", "list.sort_multi(col1, col2, ... ; asc|desc?)"),
    META_SIG("list", "sort_rows", "list.sort_rows(rows, field ; asc|desc?)"),
    META_SIG("obj", "from_kvs", "obj.from_kvs(keys, values)"),
    META_SIG("math_gpu", "calc_list", "math_gpu.calc_list(expr ; lossy?)"),
    META_SIG("math_gpu", "calc", "math_gpu.calc(expr) -> scalar"),
};

int flat_native_is_core_module(const char *mod) {
    if (!mod) {
        return 0;
    }
    return strcmp(mod, "io") == 0 || strcmp(mod, "json") == 0 || strcmp(mod, "str") == 0 ||
           strcmp(mod, FLAT_NATIVE_MODULE_DATE) == 0 || strcmp(mod, FLAT_NATIVE_MODULE_CLOCK) == 0 ||
           strcmp(mod, FLAT_NATIVE_MODULE_MEM) == 0 ||
           strcmp(mod, FLAT_NATIVE_MODULE_FILE) == 0 || strcmp(mod, "panic") == 0 ||
           strcmp(mod, "guard") == 0;
}

int flat_native_is_module_id(const char *mod) {
    static const char *const MODULE_IDS[] = {
        "io",
        "json",
        "str",
        FLAT_NATIVE_MODULE_DATE,
        FLAT_NATIVE_MODULE_CLOCK,
        FLAT_NATIVE_MODULE_HTTP,
        FLAT_NATIVE_MODULE_DOM,
        FLAT_NATIVE_MODULE_ENV,
        FLAT_NATIVE_MODULE_PATH,
        FLAT_NATIVE_MODULE_FS,
        FLAT_NATIVE_MODULE_ENC,
        FLAT_NATIVE_MODULE_RE,
        FLAT_NATIVE_MODULE_HASH,
        FLAT_NATIVE_MODULE_BYTES,
        FLAT_NATIVE_MODULE_MEM,
        FLAT_NATIVE_MODULE_FILE,
        "panic",
        "guard",
        FLAT_NATIVE_MODULE_MATH_TRIG,
        FLAT_NATIVE_MODULE_MATH_STATS,
        FLAT_NATIVE_MODULE_MATH_MDIM,
#if FLAT_WITH_MATH_GPU
        FLAT_NATIVE_MODULE_MATH_GPU,
#endif
        FLAT_NATIVE_MODULE_MATH,
        FLAT_NATIVE_MODULE_LIST,
        FLAT_NATIVE_MODULE_OBJ,
        FLAT_NATIVE_MODULE_VCX,
        FLAT_NATIVE_MODULE_EXECUTOR,
        FLAT_NATIVE_MODULE_CSV,
#if FLAT_WITH_FFI
        FLAT_NATIVE_MODULE_FFI,
#endif
#if FLAT_WITH_DBSL
        FLAT_NATIVE_MODULE_DBSL,
#endif
#if FLAT_WITH_DBMAR
        FLAT_NATIVE_MODULE_DBMAR,
#endif
#if FLAT_WITH_DBLM
        FLAT_NATIVE_MODULE_DBLM,
#endif
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
        FLAT_NATIVE_MODULE_PROC,
#endif
#if FLAT_WITH_UIBASH
        FLAT_NATIVE_MODULE_UIBASH,
#endif
        FLAT_NATIVE_MODULE_TASK,
        FLAT_NATIVE_MODULE_CHANNEL,
        FLAT_NATIVE_MODULE_SYNC,
        FLAT_NATIVE_MODULE_MQ,
        FLAT_NATIVE_MODULE_SOCKETS,
        FLAT_NATIVE_MODULE_TLS,
#if FLAT_WITH_HTTP
        FLAT_NATIVE_MODULE_WSS,
#endif
        NULL,
    };
    int i;

    if (!mod || !mod[0]) {
        return 0;
    }
    for (i = 0; MODULE_IDS[i]; i++) {
        if (strcmp(MODULE_IDS[i], mod) == 0) {
            return 1;
        }
    }
    return 0;
}

int flat_native_lookup(const char *mod, const char *func, uint16_t *out_id) {
    size_t i;
    if (!mod || !func || !out_id) {
        return -1;
    }
    for (i = 0; i < FLAT_NATIVE_COUNT; i++) {
        if (strcmp(NATIVES[i].mod, mod) == 0 && strcmp(NATIVES[i].func, func) == 0) {
            *out_id = (uint16_t)i;
            return 0;
        }
    }
    return -1;
}

const char *flat_native_name(uint16_t id) {
    if (id >= FLAT_NATIVE_COUNT) {
        return "?";
    }
    return NATIVES[id].name;
}

const char *flat_native_doc_sig(uint16_t id) {
    static _Thread_local char buf[160];

    if (id >= FLAT_NATIVE_COUNT) {
        return "?";
    }
    if (NATIVES[id].sig) {
        return NATIVES[id].sig;
    }
    snprintf(buf, sizeof buf, "%s()", NATIVES[id].name);
    return buf;
}

int flat_native_module_for_id(uint16_t id, char *mod_out, size_t mod_out_sz) {
    if (id >= FLAT_NATIVE_COUNT || !mod_out || mod_out_sz == 0) {
        return -1;
    }
    snprintf(mod_out, mod_out_sz, "%s", NATIVES[id].mod);
    return 0;
}

int flat_native_is_optional_id(uint16_t id) {
    if ((id >= (uint16_t)FLAT_NATIVE_TASK_SPAWN && id <= (uint16_t)FLAT_NATIVE_CHANNEL_DESTROY) ||
        id == (uint16_t)FLAT_NATIVE_TASK_SLEEP ||
        (id >= (uint16_t)FLAT_NATIVE_TASK_CREATE_TOPIC &&
         id <= (uint16_t)FLAT_NATIVE_TASK_WAIT_FOR_IDLE) ||
        (id >= (uint16_t)FLAT_NATIVE_SYNC_MX_CREATE && id <= (uint16_t)FLAT_NATIVE_SYNC_BR_CLOSE) ||
        (id >= (uint16_t)FLAT_NATIVE_MQ_CREATE && id <= (uint16_t)FLAT_NATIVE_UIWEB_TITLE)) return 0;
    if (id >= (uint16_t)FLAT_NATIVE_DBSL_OPEN && id <= (uint16_t)FLAT_NATIVE_DBSL_BINDS)
        return 0;
    if (id >= (uint16_t)FLAT_NATIVE_DBMAR_OPEN && id <= (uint16_t)FLAT_NATIVE_DBMAR_BINDS)
        return 0;
    if (id >= (uint16_t)FLAT_NATIVE_DBLM_OPEN && id <= (uint16_t)FLAT_NATIVE_DBLM_GET_PATH_VAL) return 0;
    if (id >= (uint16_t)FLAT_NATIVE_FFI_OPEN && id <= (uint16_t)FLAT_NATIVE_FFI_RETIRE_CALLBACK) return 0;
    if (id >= (uint16_t)FLAT_NATIVE_PANIC_IS_EXT && id <= (uint16_t)FLAT_NATIVE_PANIC_EXT_ERR_SOURCE) return 0;
    if (id >= (uint16_t)FLAT_NATIVE_GUARD_TRULY && id <= (uint16_t)FLAT_NATIVE_GUARD_FALSELY) return 0;
    if (id == (uint16_t)FLAT_NATIVE_IO_DOCS) {
        return 0;
    }
    if (id >= (uint16_t)FLAT_NATIVE_IO_CTXIN && id <= (uint16_t)FLAT_NATIVE_IO_ERRLN) {
        return 0;
    }
    if (id == (uint16_t)FLAT_NATIVE_IO_OUTCLS) {
        return 0;
    }
    return id >= (uint16_t)FLAT_NATIVE_CORE_COUNT && id < (uint16_t)FLAT_NATIVE_COUNT;
}

static int resolve_module_from_decls(const char *mod_in, const FlatOptionalNativeDecl *decls,
                                     int decl_count, char *mod_out, size_t mod_out_sz) {
    int i;
    if (!mod_in || !mod_out || mod_out_sz == 0) {
        return -1;
    }
    for (i = 0; i < decl_count; i++) {
        if (decls[i].alias[0] && strcmp(decls[i].alias, mod_in) == 0) {
            snprintf(mod_out, mod_out_sz, "%s", decls[i].module);
            return 0;
        }
    }
    snprintf(mod_out, mod_out_sz, "%s", mod_in);
    return 0;
}

int flat_native_split_call_manifest(const char *line, const FlatOptionalNativeDecl *decls,
                                    int decl_count, uint16_t *out_id, char *inner,
                                    size_t inner_max) {
    char mod[64];
    char func[32];
    char resolved[FGIR_NATIVE_MODULE_LEN];

    if (!line || !out_id || !inner) {
        return -1;
    }
    if (flat_native_parse_dotted_call(line, mod, sizeof mod, func, sizeof func, inner, inner_max) !=
        0) {
        return -1;
    }
    if (resolve_module_from_decls(mod, decls, decl_count, resolved, sizeof resolved) != 0) {
        return -1;
    }
    if (flat_native_lookup(resolved, func, out_id) != 0) {
        return -1;
    }
    if (*out_id >= (uint16_t)FLAT_NATIVE_CORE_COUNT && !flat_native_is_core_module(resolved)) {
        int i;
        int ok = 0;
        for (i = 0; i < decl_count; i++) {
            if (strcmp(decls[i].module, resolved) == 0) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            return -1;
        }
    }
    return 0;
}

int flat_native_split_call(const char *line, uint16_t *out_id, char *inner, size_t inner_max) {
    char mod[16];
    char func[32];

    if (!line || !out_id || !inner) {
        return -1;
    }
    if (flat_native_parse_dotted_call(line, mod, sizeof mod, func, sizeof func, inner, inner_max) !=
        0) {
        return -1;
    }
    return flat_native_lookup(mod, func, out_id);
}

static int looks_like_typed_number_literal(const char *line) {
    const char *colon;
    const char *p;

    if (!line) {
        return 0;
    }
    colon = strchr(line, '(');
    if (colon) {
        return 0;
    }
    colon = strrchr(line, ':');
    if (!colon || colon == line) {
        return 0;
    }
    for (p = line; p < colon; p++) {
        if (!(isdigit((unsigned char)*p) || *p == '.' || *p == '-' || *p == '+' || *p == 'e' ||
              *p == 'E')) {
            return 0;
        }
    }
    if (colon[1] == '\0') {
        return 0;
    }
    return 1;
}

int flat_native_is_call_line(const char *line) {
    char mod[64];
    char func[32];
    char inner[FGIR_MAX_LINE];
    const char *lp;
    const char *p;

    if (!line) {
        return 0;
    }
    if (looks_like_typed_number_literal(line)) {
        return 0;
    }
    lp = strchr(line, '(');
    if (lp) {
        for (p = line; p < lp; p++) {
            if (*p == '=') {
                return 0;
            }
        }
    }
    if (flat_native_parse_dotted_call(line, mod, sizeof mod, func, sizeof func, inner,
                                      sizeof inner) != 0) {
        return 0;
    }
    {
        uint16_t id;
        if (flat_native_lookup(mod, func, &id) == 0) {
            return 1;
        }
    }
    if (!flat_native_is_core_module(mod)) {
        return 1;
    }
    return 0;
}
