// Download on navigation/refresh, never while React is rendering. The renderer
// keeps only the resized pixels. Signed URLs never enter the React tree.
import {Text,View,ScrollView} from 'react-native';
import Markdown,{textPages} from '../../../../sdk/react-native/markdown';
import {rpc} from './direct';

const cache=new Map();
function assetUrl({id,name,mimeType}){
  return rpc('assets.createUrl',{resource:{
    _tag:'attachment',attachmentId:id,fileName:name,mimeType,
  }}).relativeUrl;
}
export function prepareThumbnails(rows){
  if(!globalThis.t3Thumbnail)return;
  const page=rows.flatMap(row=>row.attachments||[]).filter(a=>a.type==='image').slice(-4);
  for(const {id,name,mimeType,sizeBytes} of page){
    if(!id||!/^image\/(jpeg|png)$/i.test(mimeType)||sizeBytes>2097152)continue;
    const hit=cache.get(id);
    if(hit){
      cache.delete(id);
      cache.set(id,hit);
      continue;
    }
    let slot=cache.size;
    if(slot===8){
      const first=cache.keys().next().value;
      slot=cache.get(first).slot;
      cache.delete(first);
    }
    let ratio;
    try {
      ratio=globalThis.t3Thumbnail(assetUrl({id,name,mimeType}),slot);
    } catch {
      // A single unavailable image must not block the rest of the conversation.
    }
    cache.set(id,{slot,ratio});
  }
}

// Fetch selected files on demand. Only T3's signed relative assets are read.
export function previewAttachment(file){
  const {id,mimeType='',sizeBytes}=file;
  const info=mimeType.slice(0,70)+(sizeBytes!=null?' / '+sizeBytes+' bytes':'');
  try{
    if(file.type==='image'){
      if(!cache.get(id)?.ratio)cache.delete(id);
      prepareThumbnails([{attachments:[file]}]);
      const image=cache.get(id);
      if(image?.ratio)return {info,image,parts:[]};
    }else if(/^(text\/|application\/json\b)/i.test(mimeType)&&sizeBytes<=65536){
      const text=globalThis.t3TextAsset(assetUrl(file));
      if(text)return {info,markdown:/^text\/markdown\b/i.test(mimeType),
        parts:[...textPages(text.replace(/\r\n?/g,'\n').replace(/\t/g,'  '))]};
    }
  }catch{}
  return {info,parts:['Preview unavailable. Open this file in T3 on your computer.']};
}
export function AttachmentPreview({panel:{preview,part}}){
  const {info,image,parts,markdown}=preview;
  return <ScrollView style={{flex:1,gap:10}}>
    <Text style={{color:'#aaaaaa',fontSize:12}}>{info+(parts.length>1?' / '+(part+1)+' of '+parts.length:'')}</Text>
    {image?<View style={{width:232,height:365,thumbnail:image.slot}}/>:
      markdown?<Markdown text={parts[part]} nodeBudget={256}/>:
      <Text style={{color:'#f5f5f5',fontSize:14,lineHeight:19}}>{parts[part]}</Text>}
  </ScrollView>;
}

// ThreadFeed owns the inline collage. Thread actions opens the full preview.
export const messageImageGallery=()=>[];
export const sentImageHandoff=()=>undefined;
export const remoteAttachmentImageSource=(_,attachmentId,{name})=>({resource:{attachmentId,name}});
export const filePreviewSourceIdentifier=source=>source.resource.attachmentId;
export const useAssetUrl=(_,resource)=>resource.attachmentId;
export const useRefreshAssetUrl=()=>()=>{};
export const assetImageSource=(_,resource)=>resource;
export const MARKDOWN_IMAGE_MAX_WIDTH=198;
export function ZoomableImagePressable({children,style}){
  return <View style={style}>{children}</View>;
}
export function Image({source}){
  const thumb=cache.get(source.attachmentId);
  if(!thumb?.ratio)
    return <Text numberOfLines={2} style={{fontSize:11,color:'#aaaaaa'}}>{source.name||'Image unavailable'}</Text>;
  return <View style={{thumbnail:thumb.slot,width:'100%',height:Math.min(224,Math.round(198/thumb.ratio))}}/>;
}
