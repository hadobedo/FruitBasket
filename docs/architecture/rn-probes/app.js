var o = {n: 0, items: []};
for (var i = 0; i < 1000; i++) { o.items.push({id: i, t: "row " + i}); o.n += i; }
var p = Promise.resolve(41).then(function (x) { globalThis.answer = x + 1; });
JSON.stringify({sum: o.n, len: o.items.length, last: o.items[999].t, mapLen: new Map([[1,2]]).size});
