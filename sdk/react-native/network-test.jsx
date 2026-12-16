import React from 'react';
import {Image,View} from 'react-native';
const [plain,trusted,unknown]=TEST_URLS;

async function check(){
  const missing=await fetch(plain+'/missing');
  if(missing.ok||missing.status!==404)return false;
  const post=await fetch(plain+'/post',{method:'POST',headers:{'X-Test':'phone'},body:'hello'});
  if(!post.ok||!(await post.text()).includes('answer'))return false;
  const response=await fetch(trusted+'/json');
  if((await response.json()).answer!==42)return false;
  try{await fetch(unknown+'/fail');return false;}catch{return true;}
}

export default function Test(){
  const [ok,setOK]=React.useState(false);
  React.useEffect(()=>{check().then(setOK,()=>setOK(false));},[]);
  return <View style={{flex:1,backgroundColor:ok?'#00ff00':'#ff0000'}}>
    <Image source={{uri:plain+'/mark'}} style={{width:80,height:80}}/>
  </View>;
}
