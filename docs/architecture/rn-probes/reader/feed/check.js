function checkFeed(reply) {
  if (labels[0] !== 'Did the build pass?' || labels[1] !== '20:12' || labels[2] !== reply)
    throw Error('Wrong ThreadFeed contents ' + JSON.stringify(labels));
}
checkFeed('The build passed on the desktop.');
labels = [];
visit(frame('down'));
checkFeed('The build passed');
labels = [];
visit(frame('up'));
checkFeed('The build passed on the desktop.');
if (labels[3] !== '20:12') throw Error('Missing completed reply time');
